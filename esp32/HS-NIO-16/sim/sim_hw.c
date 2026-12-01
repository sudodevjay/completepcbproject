/* PC simulator: the KC868-A16 v3 hardware around the firmware's own io.c,
 * rs485.c and eeprom.c (which are compiled unchanged):
 *
 *   I2C      four PCF8574: 0x21 / 0x22 inputs (bit low = active), 0x24 / 0x25
 *            outputs (bit low = on). Inputs are driven from the test port.
 *   ADC1     channels 3, 5, 6, 4 = AI1..AI4, value from the test port;
 *            calibration linear, 4095 = 3300 mV
 *   UART1    RS485 line = TCP 127.0.0.1:15485 (bytes in = RX, bytes out = TX)
 *   NVS      one blob in the file sim_nvs.bin
 *   MAC      34:85:18:4E:49:01
 */
#include <winsock2.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "sim.h"
#include "esp_mac.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_cali_scheme.h"

/* ------------------------------------------------------------------ state */

uint16_t sim_di;            /* bit n = DI n+1 active */
uint16_t sim_ai[4];         /* raw 0..4095 */
uint8_t  sim_pcf_out[2] = { 0xFF, 0xFF };   /* last bytes written to 0x24 / 0x25 */
uint8_t  sim_pcf_in_latch[2] = { 0xFF, 0xFF };
int      sim_i2c_fail;      /* 1 = every expander stops answering */

/* ------------------------------------------------------------------ MAC */

esp_err_t esp_read_mac(uint8_t *mac, esp_mac_type_t type)
{
    static const uint8_t m[6] = { 0x34, 0x85, 0x18, 0x4E, 0x49, 0x01 };
    (void)type;
    memcpy(mac, m, 6);
    return ESP_OK;
}

/* ------------------------------------------------------------------ NVS */

#define NVS_FILE "sim_nvs.bin"          /* key "settings"; other keys: sim_nvs_<key>.bin */

static const char *nvs_file(const char *key)
{
    static char name[64];

    if (strcmp(key, "settings") == 0)
    {
        return NVS_FILE;
    }
    snprintf(name, sizeof(name), "sim_nvs_%s.bin", key);
    return name;
}

esp_err_t nvs_flash_init(void)  { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { remove(NVS_FILE); remove(nvs_file("do_state")); return ESP_OK; }

esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h)
{
    (void)ns; (void)mode;
    *h = 1;
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len)
{
    FILE *f = fopen(nvs_file(key), "rb");
    size_t n;
    static uint8_t buf[8192];

    (void)h;
    if (!f)
    {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (out == NULL || *len < n)
    {
        *len = n;
        return out ? ESP_FAIL : ESP_OK;
    }
    memcpy(out, buf, n);
    *len = n;
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *val, size_t len)
{
    FILE *f = fopen(nvs_file(key), "wb");
    (void)h;
    if (!f)
    {
        return ESP_FAIL;
    }
    fwrite(val, 1, len, f);
    fclose(f);
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
void nvs_close(nvs_handle_t h)       { (void)h; }

/* ------------------------------------------------------------------ I2C + PCF8574 */

struct sim_i2c_dev { uint16_t addr; };
static struct sim_i2c_dev s_dev[8];
static int s_ndev;

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *c, i2c_master_bus_handle_t *bus)
{
    (void)c;
    *bus = (i2c_master_bus_handle_t)1;
    return ESP_OK;
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *c, i2c_master_dev_handle_t *dev)
{
    (void)bus;
    if (s_ndev >= 8)
    {
        return ESP_FAIL;
    }
    s_dev[s_ndev].addr = c->device_address;
    *dev = &s_dev[s_ndev++];
    return ESP_OK;
}

static int pcf_index(uint16_t a)
{
    switch (a)
    {
        case 0x21: return 0;
        case 0x22: return 1;
        case 0x24: return 2;
        case 0x25: return 3;
        default:   return -1;
    }
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t dev, const uint8_t *buf, size_t len, int timeout_ms)
{
    int k = pcf_index(dev->addr);
    (void)timeout_ms;
    if (k < 0 || len != 1 || sim_i2c_fail)
    {
        return ESP_FAIL;
    }
    if (k < 2)
    {
        sim_pcf_in_latch[k] = buf[0];
    }
    else
    {
        sim_pcf_out[k - 2] = buf[0];
    }
    return ESP_OK;
}

esp_err_t i2c_master_receive(i2c_master_dev_handle_t dev, uint8_t *buf, size_t len, int timeout_ms)
{
    int k = pcf_index(dev->addr);
    (void)timeout_ms;
    if (k < 0 || len != 1 || sim_i2c_fail)
    {
        return ESP_FAIL;
    }
    if (k < 2)
    {
        /* quasi-bidirectional: a pin reads low if it was written low or the
         * optocoupler pulls it low (input active) */
        uint8_t active = (uint8_t)(sim_di >> (8 * k));
        buf[0] = (uint8_t)(sim_pcf_in_latch[k] & ~active);
    }
    else
    {
        buf[0] = sim_pcf_out[k - 2];
    }
    return ESP_OK;
}

/* ------------------------------------------------------------------ ADC */

esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *c, adc_oneshot_unit_handle_t *h)
{
    (void)c;
    *h = (adc_oneshot_unit_handle_t)1;
    return ESP_OK;
}

esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t h, adc_channel_t ch, const adc_oneshot_chan_cfg_t *c)
{
    (void)h; (void)ch; (void)c;
    return ESP_OK;
}

esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t h, adc_channel_t ch, int *raw)
{
    (void)h;
    switch (ch)         /* AI1..4 = GPIO 4, 6, 7, 5 = ADC1 ch 3, 5, 6, 4 */
    {
        case 3: *raw = sim_ai[0]; break;
        case 5: *raw = sim_ai[1]; break;
        case 6: *raw = sim_ai[2]; break;
        case 4: *raw = sim_ai[3]; break;
        default: return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t adc_cali_create_scheme_curve_fitting(const adc_cali_curve_fitting_config_t *c, adc_cali_handle_t *h)
{
    (void)c;
    *h = (adc_cali_handle_t)1;
    return ESP_OK;
}

esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t h, int raw, int *mv)
{
    (void)h;
    *mv = (raw * 3300 + 2047) / 4095;
    return ESP_OK;
}

/* ------------------------------------------------------------------ UART1 (RS485) */

static uint8_t  s_rx[4096];
static unsigned s_rx_head, s_rx_tail;
SOCKET          sim_rs = INVALID_SOCKET;
unsigned long   sim_rs_baud;

void sim_uart_rx(const uint8_t *p, int n)
{
    for (int i = 0; i < n; i++)
    {
        unsigned next = (s_rx_head + 1u) % sizeof(s_rx);
        if (next != s_rx_tail)
        {
            s_rx[s_rx_head] = p[i];
            s_rx_head = next;
        }
    }
}

esp_err_t uart_driver_install(uart_port_t p, int rx, int tx, int q, void *qh, int fl)
{
    (void)p; (void)rx; (void)tx; (void)q; (void)qh; (void)fl;
    return ESP_OK;
}

esp_err_t uart_param_config(uart_port_t p, const uart_config_t *c)
{
    (void)p;
    sim_rs_baud = (unsigned long)c->baud_rate;
    return ESP_OK;
}

esp_err_t uart_set_pin(uart_port_t p, int tx, int rx, int rts, int cts)
{
    (void)p; (void)tx; (void)rx; (void)rts; (void)cts;
    return ESP_OK;
}

esp_err_t uart_set_rx_timeout(uart_port_t p, uint8_t t) { (void)p; (void)t; return ESP_OK; }

int uart_write_bytes(uart_port_t p, const void *src, size_t n)
{
    (void)p;
    if (sim_rs != INVALID_SOCKET)
    {
        send(sim_rs, (const char *)src, (int)n, 0);
    }
    return (int)n;
}

esp_err_t uart_wait_tx_done(uart_port_t p, int ticks) { (void)p; (void)ticks; return ESP_OK; }

esp_err_t uart_get_buffered_data_len(uart_port_t p, size_t *n)
{
    (void)p;
    *n = (s_rx_head + sizeof(s_rx) - s_rx_tail) % sizeof(s_rx);
    return ESP_OK;
}

int uart_read_bytes(uart_port_t p, void *buf, uint32_t n, int ticks)
{
    uint8_t *b = (uint8_t *)buf;
    uint32_t k = 0;
    (void)p; (void)ticks;
    while (k < n && s_rx_tail != s_rx_head)
    {
        b[k++] = s_rx[s_rx_tail];
        s_rx_tail = (s_rx_tail + 1u) % sizeof(s_rx);
    }
    return (int)k;
}
