/**
  ******************************************************************************
  * @file    main.c
  * @brief   HS-NIO-16: network I/O controller on the KinCony KC868-A16 v3,
  *          16 DI, 16 DO, 4 AI, set up from a web page.
  *
  *   Web page      http://<ip>/  (admin / Housys@123)       http.c, web/index.html
  *   String        TCP server / client, UDP server / client  cmd.c, net.c
  *   HTTP URL API  /cmd?s=<secret>&c=DO1=1                    http.c
  *   MQTT          state + command topics                    mqtt.c
  *   Modbus TCP    port 502                                  modbus.c
  *   BACnet/IP     UDP server protocol, port 47808           bacnet.c, bacnet_obj.c
  *   RS485         Modbus-RTU slave or String                rs485.c
  *   Tuya          Smart Life app (TuyaLink cloud)           tuya.c
  *   Pin map       main.h
  *
  * One task runs the same polled main loop as the STM32 version; lwIP and
  * the Ethernet driver run in their own ESP-IDF tasks.
  ******************************************************************************
  */
#include "main.h"
#include "w5500.h"
#include "eeprom.h"
#include "settings.h"
#include "io.h"
#include "net.h"
#include "rs485.h"
#include "bacnet.h"
#include "tuya.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "main";

void app_main(void)
{
    bool net_ready, link = false, link_was = false;
    uint32_t retry_at = 0;

    if (!eeprom_init())
    {
        ESP_LOGE(TAG, "NVS not usable: running on the defaults");
    }
    if (!settings_load())
    {
        ESP_LOGW(TAG, "no stored settings: factory defaults");
    }
    io_init();                  /* outputs to their power-on state */
    rs485_init();
    bacnet_init();
    tuya_init();
    net_ready = net_init();

    ESP_LOGI(TAG, "%s %s ready, web page on %u.%u.%u.%u%s", BOARD_MODEL, FW_VERSION,
             g_settings.ip[0], g_settings.ip[1], g_settings.ip[2], g_settings.ip[3],
             g_settings.dhcp_en ? " (DHCP on)" : "");

    for (;;)
    {
        uint32_t ev;

        io_poll();
        rs485_poll();
        tuya_poll();            /* Smart Life commands, reports, reconnects */

        if (!net_ready)
        {
            /* W5500 did not answer: retry every 2 s */
            if ((millis() - retry_at) >= 2000u)
            {
                retry_at = millis();
                net_ready = net_init();
            }
        }
        else
        {
            link = w5500_link_up();
            if (link && !link_was)
            {
                net_link_up();
            }
            else if (!link && link_was)
            {
                net_link_down();    /* cable pulled: the peers are gone */
            }
            link_was = link;
            if (link)
            {
                net_poll();
            }
        }

        ev = io_take_events();
        if (ev)
        {
            rs485_events(ev);
            if (link)
            {
                net_events(ev);
            }
        }

        vTaskDelay(1);          /* 1 ms: lets the idle task feed the watchdog */
    }
}
