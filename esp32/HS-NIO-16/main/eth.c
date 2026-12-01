/**
  ******************************************************************************
  * @file    eth.c
  * @brief   Ethernet start: W5500 through ESP-IDF esp_eth (espressif/w5500
  *          driver) + esp_netif / lwIP, static IP or DHCP, link state.
  *          The sockets on top are in sock.c. See w5500.h.
  ******************************************************************************
  */
#include "w5500.h"
#include <string.h>
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_eth.h"
#include "esp_eth_mac_w5500.h"
#include "esp_eth_phy_w5500.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"

static const char *TAG = "eth";

/* ======================================================================= Ethernet */

static esp_netif_t       *s_netif;
static esp_eth_handle_t   s_eth;
static volatile bool      s_link;       /* cable in */
static volatile bool      s_has_ip;     /* static set up, or DHCP lease */
static bool               s_dhcp;

static void on_eth(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)data;
    if (id == ETHERNET_EVENT_CONNECTED)
    {
        s_link = true;
        ESP_LOGI(TAG, "link up");
    }
    else if (id == ETHERNET_EVENT_DISCONNECTED)
    {
        s_link = false;
        if (s_dhcp)
        {
            s_has_ip = false;
        }
        ESP_LOGI(TAG, "link down");
    }
}

static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base;
    if (id == IP_EVENT_ETH_GOT_IP)
    {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        s_has_ip = true;
        ESP_LOGI(TAG, "IP " IPSTR, IP2STR(&e->ip_info.ip));
    }
    else if (id == IP_EVENT_ETH_LOST_IP && s_dhcp)
    {
        s_has_ip = false;
    }
}

static esp_ip4_addr_t ip4(const uint8_t b[4])
{
    esp_ip4_addr_t a;
    a.addr = ESP_IP4TOADDR(b[0], b[1], b[2], b[3]);
    return a;
}

bool w5500_init(const w5500_config_t *cfg)
{
    static bool once;
    esp_eth_mac_t *mac = NULL;
    esp_eth_phy_t *phy = NULL;

    if (!once)
    {
        esp_netif_config_t ncfg = ESP_NETIF_DEFAULT_ETH();
        spi_bus_config_t bus =
        {
            .sclk_io_num = PIN_ETH_SCLK,
            .mosi_io_num = PIN_ETH_MOSI,
            .miso_io_num = PIN_ETH_MISO,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
        };

        ESP_ERROR_CHECK(esp_netif_init());
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        ESP_ERROR_CHECK(gpio_install_isr_service(0));
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
        ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth, NULL));
        ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_ip, NULL));
        s_netif = esp_netif_new(&ncfg);
        once = true;
    }

    spi_device_interface_config_t dev =
    {
        .mode = 0,
        .clock_speed_hz = ETH_SPI_MHZ * 1000 * 1000,
        .spics_io_num = PIN_ETH_CS,
        .queue_size = 20,
    };
    eth_w5500_config_t wcfg = ETH_W5500_DEFAULT_CONFIG(SPI2_HOST, &dev);
    eth_mac_config_t mcfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t pcfg = ETH_PHY_DEFAULT_CONFIG();

    wcfg.base.int_gpio_num = PIN_ETH_INT;
    pcfg.reset_gpio_num = PIN_ETH_RST;
    pcfg.phy_addr = 0;

    mac = esp_eth_mac_new_w5500(&wcfg, &mcfg);
    phy = esp_eth_phy_new_w5500(&pcfg);
    if (mac == NULL || phy == NULL)
    {
        goto fail;
    }

    esp_eth_config_t ecfg = ETH_DEFAULT_CONFIG(mac, phy);
    if (esp_eth_driver_install(&ecfg, &s_eth) != ESP_OK)
    {
        ESP_LOGW(TAG, "W5500 does not answer");
        s_eth = NULL;
        goto fail;
    }
    ESP_ERROR_CHECK(esp_eth_ioctl(s_eth, ETH_CMD_S_MAC_ADDR, (void *)cfg->mac));
    ESP_ERROR_CHECK(esp_netif_set_mac(s_netif, (uint8_t *)cfg->mac));
    ESP_ERROR_CHECK(esp_netif_attach(s_netif, esp_eth_new_netif_glue(s_eth)));

    s_dhcp = cfg->dhcp;
    if (!s_dhcp)
    {
        esp_netif_ip_info_t info = { .ip = ip4(cfg->ip), .netmask = ip4(cfg->subnet), .gw = ip4(cfg->gateway) };
        (void)esp_netif_dhcpc_stop(s_netif);
        ESP_ERROR_CHECK(esp_netif_set_ip_info(s_netif, &info));
        {
            /* static setup has no DNS server: the gateway, then 8.8.8.8
             * (Tuya cloud and NTP are reached by name) */
            esp_netif_dns_info_t d = { 0 };
            d.ip.type = ESP_IPADDR_TYPE_V4;
            d.ip.u_addr.ip4 = ip4(cfg->gateway);
            (void)esp_netif_set_dns_info(s_netif, ESP_NETIF_DNS_MAIN, &d);
            d.ip.u_addr.ip4.addr = ESP_IP4TOADDR(8, 8, 8, 8);
            (void)esp_netif_set_dns_info(s_netif, ESP_NETIF_DNS_BACKUP, &d);
        }
        s_has_ip = true;
    }
    ESP_ERROR_CHECK(esp_eth_start(s_eth));
    return true;

fail:
    if (mac) mac->del(mac);
    if (phy) phy->del(phy);
    return false;
}

bool w5500_link_up(void)
{
    return s_link && s_has_ip;
}

void w5500_current_ip(uint8_t ip[4], uint8_t subnet[4], uint8_t gateway[4])
{
    esp_netif_ip_info_t info;

    memset(&info, 0, sizeof(info));
    if (s_netif)
    {
        (void)esp_netif_get_ip_info(s_netif, &info);
    }
    memcpy(ip, &info.ip.addr, 4);           /* lwIP keeps addresses in network order */
    memcpy(subnet, &info.netmask.addr, 4);
    memcpy(gateway, &info.gw.addr, 4);
}

void w5500_broadcast_ip(uint8_t ip[4])
{
    uint8_t a[4], m[4], g[4];

    w5500_current_ip(a, m, g);
    for (uint8_t i = 0; i < 4; i++)
    {
        ip[i] = (uint8_t)(a[i] | (uint8_t)~m[i]);
    }
}

