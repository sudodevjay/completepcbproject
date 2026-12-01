/**
  ******************************************************************************
  * @file    io.c
  * @brief   See io.h. KC868-A16 v3 hardware:
  *
  *   DI : PCF8574 0x21 (DI 1..8) + 0x22 (DI 9..16), polled every DI_PERIOD_MS
  *        (the expanders' INT lines are not wired to the ESP32), debounced
  *        (state must hold DEBOUNCE_MS). Optocoupler pulls the bit low.
  *   DO : PCF8574 0x24 (DO 1..8) + 0x25 (DO 9..16), bit low = output on.
  *        The PCF8574 powers up with every bit high = every output off.
  *   AI : ADC1 oneshot, 12 dB attenuation, curve-fitting calibration,
  *        one channel per AI_PERIOD_MS, low-pass filtered.
  *
  * Everything runs in the main loop task (no locking needed).
  ******************************************************************************
  */
#include "io.h"
#include "settings.h"
#include "eeprom.h"
#include "esp_log.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"

#define DEBOUNCE_MS     20u
#define DI_PERIOD_MS    5u
#define AI_PERIOD_MS    5u
#define I2C_TIMEOUT_MS  20
#define STATE_SAVE_MS   3000u   /* "Last" power-on: save once the outputs are quiet this long (flash wear) */

static const char *TAG = "io";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_pcf_di[2], s_pcf_do[2];
static bool     s_bus_ok;
static bool     s_pcf_ok[4];

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t         s_cali;
static const adc_channel_t       s_ai_ch[AI_COUNT] = AI_ADC_CHANNELS;

static uint32_t s_di_raw;           /* last sample, active = 1, before invert */
static uint32_t s_di_stable;        /* debounced, before invert */
static uint32_t s_di_since[DI_COUNT];
static uint32_t s_di_at;
static uint32_t s_di_wait = DI_PERIOD_MS;   /* longer while an expander does not answer */
static uint32_t s_do_retry_at;
static uint32_t s_do;               /* bit n = DO n on */
static uint8_t  s_do_dirty;         /* bit 0 / 1 = expander 0x24 / 0x25 needs a write */
static uint32_t s_pulse_end[DO_COUNT];
static uint32_t s_pulse_on;
static uint16_t s_ai[AI_COUNT];
static uint16_t s_ai_acc[AI_COUNT];
static uint16_t s_ai_mv[AI_COUNT];
static uint32_t s_events;
static uint8_t  s_ai_next;
static uint32_t s_ai_at;
static uint32_t s_saved;            /* output mask last written to NVS */
static uint32_t s_save_at;          /* when the outputs last changed */

/* ---- PCF8574 ------------------------------------------------------------------ */

static i2c_master_dev_handle_t pcf_add(uint8_t addr)
{
    i2c_device_config_t d =
    {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = I2C_FREQ_HZ,
    };
    i2c_master_dev_handle_t h = NULL;

    if (i2c_master_bus_add_device(s_bus, &d, &h) != ESP_OK)
    {
        return NULL;
    }
    return h;
}

static bool pcf_write(i2c_master_dev_handle_t h, uint8_t v)
{
    return h && i2c_master_transmit(h, &v, 1, I2C_TIMEOUT_MS) == ESP_OK;
}

static bool pcf_read(i2c_master_dev_handle_t h, uint8_t *v)
{
    return h && i2c_master_receive(h, v, 1, I2C_TIMEOUT_MS) == ESP_OK;
}

/* the byte for output expander k (0 = DO 1..8, 1 = DO 9..16) */
static uint8_t do_byte(uint8_t k)
{
    uint8_t on = (uint8_t)(s_do >> (8u * k));
    return (DO_ACTIVE_LOW != 0) ? (uint8_t)~on : on;
}

static void do_flush(void)
{
    for (uint8_t k = 0; k < 2; k++)
    {
        if (s_do_dirty & (1u << k))
        {
            s_pcf_ok[2 + k] = pcf_write(s_pcf_do[k], do_byte(k));
            if (s_pcf_ok[2 + k])
            {
                s_do_dirty &= (uint8_t)~(1u << k);
            }
        }
    }
}

/* all 16 inputs, active = 1; false if an expander did not answer */
static bool di_sample(uint32_t *m)
{
    uint8_t b[2] = { 0xFF, 0xFF };
    bool ok = true;

    for (uint8_t k = 0; k < 2; k++)
    {
        s_pcf_ok[k] = pcf_read(s_pcf_di[k], &b[k]);
        ok = ok && s_pcf_ok[k];
    }
    if (DI_ACTIVE_LOW)
    {
        b[0] = (uint8_t)~b[0];
        b[1] = (uint8_t)~b[1];
    }
    *m = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
    return ok;
}

/* ---- init --------------------------------------------------------------------- */

static void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t u = { .unit_id = ADC_UNIT_1 };
    adc_oneshot_chan_cfg_t c = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };
    adc_cali_curve_fitting_config_t cc = { .unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };

    if (adc_oneshot_new_unit(&u, &s_adc) != ESP_OK)
    {
        s_adc = NULL;
        ESP_LOGE(TAG, "ADC1 init failed");
        return;
    }
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        (void)adc_oneshot_config_channel(s_adc, s_ai_ch[i], &c);
    }
    if (adc_cali_create_scheme_curve_fitting(&cc, &s_cali) != ESP_OK)
    {
        s_cali = NULL;          /* no eFuse calibration: plain linear estimate */
        ESP_LOGW(TAG, "no ADC calibration in eFuse");
    }
}

void io_init(void)
{
    i2c_master_bus_config_t bc =
    {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    /* power-on states first, so the first write already sets them */
    if (!eeprom_state_read(&s_saved))
    {
        s_saved = 0;        /* nothing stored yet: "Last" starts off */
    }
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        uint8_t p = g_settings.dout[i].power_on;

        if (p == DO_PWR_ON || (p == DO_PWR_LAST && (s_saved & (1u << i))))
        {
            s_do |= 1u << i;
        }
    }
    s_do_dirty = 0x03;

    s_bus_ok = (i2c_new_master_bus(&bc, &s_bus) == ESP_OK);
    if (s_bus_ok)
    {
        s_pcf_di[0] = pcf_add(PCF_DI_LO);
        s_pcf_di[1] = pcf_add(PCF_DI_HI);
        s_pcf_do[0] = pcf_add(PCF_DO_LO);
        s_pcf_do[1] = pcf_add(PCF_DO_HI);

        do_flush();
        /* inputs: all bits high = weak pull-up, the optocoupler pulls low */
        s_pcf_ok[0] = pcf_write(s_pcf_di[0], 0xFF);
        s_pcf_ok[1] = pcf_write(s_pcf_di[1], 0xFF);
    }
    else
    {
        ESP_LOGE(TAG, "I2C bus init failed");
    }
    for (uint8_t i = 0; i < 4; i++)
    {
        if (!s_pcf_ok[i])
        {
            static const uint8_t a[4] = { PCF_DI_LO, PCF_DI_HI, PCF_DO_LO, PCF_DO_HI };
            ESP_LOGW(TAG, "PCF8574 0x%02X does not answer", a[i]);
        }
    }

    adc_init();

    /* first input state without events, actions or debounce delay */
    (void)di_sample(&s_di_raw);
    s_di_stable = s_di_raw;
}

bool io_ok(void)
{
    return s_bus_ok && s_pcf_ok[0] && s_pcf_ok[1] && s_pcf_ok[2] && s_pcf_ok[3];
}

/* ---- outputs ----------------------------------------------------------------- */

static void do_write(uint8_t n, bool on)
{
    uint32_t bit = 1u << n;

    if (((s_do & bit) != 0) != on)
    {
        s_do ^= bit;
        s_events |= EV_DO(n);
        s_do_dirty |= (uint8_t)(1u << (n / 8u));
        s_save_at = millis();
        do_flush();
    }
}

bool io_do(uint8_t n)
{
    return n < DO_COUNT && (s_do & (1u << n)) != 0;
}

uint32_t io_do_mask(void)
{
    return s_do;
}

void io_do_set(uint8_t n, bool on)
{
    if (n < DO_COUNT)
    {
        s_pulse_on &= ~(1u << n);
        do_write(n, on);
    }
}

void io_do_toggle(uint8_t n)
{
    io_do_set(n, !io_do(n));
}

void io_do_pulse(uint8_t n, uint16_t ms)
{
    if (n < DO_COUNT)
    {
        do_write(n, true);
        s_pulse_end[n] = millis() + ms;
        s_pulse_on |= 1u << n;
    }
}

void io_do_all(bool on)
{
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        io_do_set(i, on);
    }
}

/* ---- inputs ------------------------------------------------------------------- */

bool io_di(uint8_t n)
{
    if (n >= DI_COUNT)
    {
        return false;
    }
    return (((s_di_stable >> n) & 1u) != 0) != (g_settings.di[n].invert != 0);
}

uint32_t io_di_mask(void)
{
    uint32_t m = 0;

    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        if (io_di(i))
        {
            m |= 1u << i;
        }
    }
    return m;
}

static void di_action(uint8_t n, bool active)
{
    const di_cfg_t *c = &g_settings.di[n];
    uint8_t t = (uint8_t)(c->target - 1u);

    if (t >= DO_COUNT)
    {
        return;
    }
    switch (c->action)
    {
        case DI_ACT_FOLLOW: io_do_set(t, active); break;
        case DI_ACT_TOGGLE: if (active) io_do_toggle(t); break;
        case DI_ACT_PULSE:  if (active) io_do_pulse(t, c->pulse_ms); break;
        case DI_ACT_ON:     if (active) io_do_set(t, true); break;
        case DI_ACT_OFF:    if (active) io_do_set(t, false); break;
        case DI_ACT_TOGGLE_ANY: io_do_toggle(t); break;    /* both edges */
        default: break;
    }
}

static void di_poll(void)
{
    uint32_t now = millis(), m;

    if ((now - s_di_at) < s_di_wait)
    {
        return;
    }
    s_di_at = now;
    if (!di_sample(&m))
    {
        s_di_wait = 500u;   /* keep the last state, try again in 0.5 s (each failure blocks up to I2C_TIMEOUT_MS) */
        return;
    }
    s_di_wait = DI_PERIOD_MS;

    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        uint32_t bit = 1u << i;
        bool active = (m & bit) != 0;

        if (active != ((s_di_raw & bit) != 0))
        {
            s_di_raw ^= bit;
            s_di_since[i] = now;            /* changed: start the debounce time */
        }
        else if ((s_di_raw & bit) != (s_di_stable & bit) && (now - s_di_since[i]) >= DEBOUNCE_MS)
        {
            s_di_stable ^= bit;
            s_events |= EV_DI(i);
            di_action(i, io_di(i));
        }
    }
}

/* ---- analog --------------------------------------------------------------------- */

uint16_t io_ai(uint8_t n)
{
    return (n < AI_COUNT) ? s_ai[n] : 0u;
}

uint16_t io_ai_mv(uint8_t n)
{
    return (n < AI_COUNT) ? s_ai_mv[n] : 0u;
}

uint32_t io_ai_val(uint8_t n)
{
    if (n >= AI_COUNT)
    {
        return 0;
    }
    return (uint32_t)s_ai_mv[n] * g_settings.ai[n].scale / 1000u;
}

static void ai_poll(void)
{
    uint8_t n = s_ai_next;
    int raw = 0, mv = 0;

    if (s_adc == NULL || (millis() - s_ai_at) < AI_PERIOD_MS)
    {
        return;
    }
    s_ai_at = millis();
    if (adc_oneshot_read(s_adc, s_ai_ch[n], &raw) == ESP_OK)
    {
        /* low-pass, 1/4 of each new sample, kept at 4x scale so it settles
         * on the exact value */
        s_ai_acc[n] = (uint16_t)(s_ai_acc[n] - s_ai_acc[n] / 4u + (uint16_t)raw);
        s_ai[n] = (uint16_t)(s_ai_acc[n] / 4u);
        if (s_cali == NULL || adc_cali_raw_to_voltage(s_cali, s_ai[n], &mv) != ESP_OK)
        {
            mv = (int)((uint32_t)s_ai[n] * 3100u / AI_MAX_RAW);
        }
        s_ai_mv[n] = (uint16_t)mv;
    }
    s_ai_next = (uint8_t)((n + 1u) % AI_COUNT);
}

/* ---- no analog outputs on the A16 v3 ----------------------------------------- */

uint16_t io_ao(uint8_t n)
{
    (void)n;
    return 0;
}

void io_ao_set(uint8_t n, uint16_t v)
{
    (void)n;
    (void)v;
}

/* ---- "Last" power-on state ----------------------------------------------------- */

/* Keeps the output states in NVS for the outputs set to "Last". Written only
 * after the outputs stayed unchanged for STATE_SAVE_MS, so a burst of switching
 * costs one write. A running pulse is saved as off. */
static void state_save_poll(void)
{
    uint32_t last = 0, m;

    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        if (g_settings.dout[i].power_on == DO_PWR_LAST)
        {
            last |= 1u << i;
        }
    }
    m = s_do & ~s_pulse_on & last;
    if (m == (s_saved & last) || (millis() - s_save_at) < STATE_SAVE_MS)
    {
        return;
    }
    if (eeprom_state_write(m))
    {
        s_saved = m;
    }
    else
    {
        s_save_at = millis();   /* try again later */
    }
}

/* ---- poll ------------------------------------------------------------------------- */

void io_poll(void)
{
    uint32_t now = millis();

    di_poll();
    ai_poll();

    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        if ((s_pulse_on & (1u << i)) && (int32_t)(now - s_pulse_end[i]) >= 0)
        {
            s_pulse_on &= ~(1u << i);
            do_write(i, false);
        }
    }
    if (s_do_dirty && (now - s_do_retry_at) >= 500u)
    {
        s_do_retry_at = now;
        do_flush();     /* retry a write the bus refused */
    }
    state_save_poll();
}

uint32_t io_take_events(void)
{
    uint32_t e = s_events;

    s_events = 0;
    return e;
}
