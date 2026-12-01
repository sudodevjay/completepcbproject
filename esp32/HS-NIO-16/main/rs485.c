/**
  ******************************************************************************
  * @file    rs485.c
  * @brief   See rs485.h. ESP-IDF UART driver on UART1.
  *
  * Modbus RTU frames end with a gap of 3.5 characters (fixed 1.75 ms above
  * 19200 baud, Modbus over serial line spec 2.5.1.1). The UART driver hands
  * bytes over after its RX timeout (set to 3 characters), and the gap is
  * timed from the last bytes taken out of the driver.
  ******************************************************************************
  */
#include "rs485.h"
#include "settings.h"
#include "modbus.h"
#include "cmd.h"
#include "util.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include <string.h>

#define RS_UART     UART_NUM_1
#define RX_BUF      1024
#define FRAME_MAX   256u

static bool     s_on;
static int64_t  s_last_rx_us;
static uint32_t s_gap_us;
static uint8_t  s_frame[FRAME_MAX];
static uint16_t s_frame_len;
static line_t   s_line;

/* ---- low level ---------------------------------------------------------------- */

static void tx(const uint8_t *p, uint16_t n)
{
    (void)uart_write_bytes(RS_UART, p, n);
    (void)uart_wait_tx_done(RS_UART, pdMS_TO_TICKS(500));
}

static void tx_cb(const char *s, uint16_t len, void *ctx)
{
    (void)ctx;
    tx((const uint8_t *)s, len);
}

static uint16_t rx_take(uint8_t *buf, uint16_t max)
{
    size_t avail = 0;
    int n;

    (void)uart_get_buffered_data_len(RS_UART, &avail);
    if (avail == 0)
    {
        return 0;
    }
    if (avail > max)
    {
        avail = max;
    }
    n = uart_read_bytes(RS_UART, buf, avail, 0);
    if (n > 0)
    {
        s_last_rx_us = esp_timer_get_time();
        return (uint16_t)n;
    }
    return 0;
}

/* ---- init ----------------------------------------------------------------------- */

void rs485_init(void)
{
    const settings_t *c = &g_settings;
    uart_config_t u =
    {
        .baud_rate = (int)c->rs_baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = (c->rs_parity == 1u) ? UART_PARITY_EVEN : (c->rs_parity == 2u) ? UART_PARITY_ODD : UART_PARITY_DISABLE,
        .stop_bits = (c->rs_stop == 2u) ? UART_STOP_BITS_2 : UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uint32_t char_bits;

    s_on = c->rs_en != 0;
    if (!s_on)
    {
        return;
    }
    if (uart_driver_install(RS_UART, RX_BUF, 0, 0, NULL, 0) != ESP_OK ||
        uart_param_config(RS_UART, &u) != ESP_OK ||
        uart_set_pin(RS_UART, PIN_RS485_TX, PIN_RS485_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
    {
        ESP_LOGE("rs485", "UART1 setup failed");
        s_on = false;
        return;
    }
    (void)uart_set_rx_timeout(RS_UART, 3);
    (void)gpio_pullup_en(PIN_RS485_RX);        /* open line reads idle */

    char_bits = 1u + 8u + (c->rs_parity ? 1u : 0u) + c->rs_stop;
    s_gap_us = (c->rs_baud > 19200u) ? 1750u : (35u * char_bits * 100000u) / c->rs_baud;
}

/* ---- Modbus RTU --------------------------------------------------------------- */

static void rtu_frame(void)
{
    uint16_t n = s_frame_len, plen;
    uint8_t addr;

    s_frame_len = 0;
    if (n < 4 || modbus_crc(s_frame, n) != 0)
    {
        return;     /* too short or bad CRC (CRC over a frame + its CRC is 0) */
    }
    addr = s_frame[0];
    if (addr != g_settings.rs_addr && addr != 0)
    {
        return;     /* for another slave */
    }

    plen = modbus_pdu(s_frame + 1, (uint16_t)(n - 3u), (uint16_t)(FRAME_MAX - 3u));
    if (addr == 0)
    {
        return;     /* broadcast: executed, never answered */
    }
    {
        uint16_t crc = modbus_crc(s_frame, (uint16_t)(plen + 1u));
        s_frame[plen + 1u] = (uint8_t)crc;          /* CRC low byte first */
        s_frame[plen + 2u] = (uint8_t)(crc >> 8);
        tx(s_frame, (uint16_t)(plen + 3u));
    }
}

static void rtu_poll(void)
{
    uint8_t buf[128];
    uint16_t n;

    while ((n = rx_take(buf, sizeof(buf))) > 0)
    {
        for (uint16_t i = 0; i < n; i++)
        {
            if (s_frame_len < FRAME_MAX)
            {
                s_frame[s_frame_len++] = buf[i];
            }
        }
    }
    if (s_frame_len > 0 && (esp_timer_get_time() - s_last_rx_us) >= (int64_t)s_gap_us)
    {
        rtu_frame();
    }
}

/* ---- public ------------------------------------------------------------------- */

void rs485_poll(void)
{
    if (!s_on)
    {
        return;
    }
    if (g_settings.rs_proto == PROTO_MODBUS_RTU)
    {
        rtu_poll();
    }
    else
    {
        uint8_t buf[64];
        uint16_t n;

        while ((n = rx_take(buf, sizeof(buf))) > 0)
        {
            cmd_feed(&s_line, buf, n, tx_cb, NULL);
        }
    }
}

void rs485_events(uint32_t ev)
{
    char buf[400];
    sb_t sb;

    if (!s_on || g_settings.rs_proto != PROTO_STRING)
    {
        return;
    }
    sb_init(&sb, buf, sizeof(buf));
    cmd_events(ev, &sb);
    if (sb.len)
    {
        tx((const uint8_t *)buf, sb.len);
    }
}
