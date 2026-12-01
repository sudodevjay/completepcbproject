/**
  ******************************************************************************
  * @file    io.c
  * @brief   See io.h. Register level (RM0368).
  *
  *   DI : GPIO input with pull-up, debounced (state must hold DEBOUNCE_MS)
  *   DO : GPIO push-pull; pulse = on now, off after pulse ms
  *   AI : ADC1, one channel converted per call (software start), averaged
  *   AO : TIM3 CH1..CH4 PWM, 80 MHz / 8 / 1000 = 10 kHz, duty 0..1000
  ******************************************************************************
  */
#include "io.h"
#include "settings.h"

#define DEBOUNCE_MS     20u
#define ADC_PERIOD_MS   5u          /* one channel per period */

typedef struct
{
    GPIO_TypeDef *port;
    uint8_t       pin;              /* pin number 0..15 */
} pin_t;

static const pin_t s_di_pin[DI_COUNT] =
{
    { GPIOA, 1 },  { GPIOB, 12 }, { GPIOB, 13 }, { GPIOB, 14 },
    { GPIOB, 15 }, { GPIOC, 10 }, { GPIOC, 11 }, { GPIOC, 12 },
};

static const pin_t s_do_pin[DO_COUNT] =
{
    { GPIOA, 12 }, { GPIOA, 11 }, { GPIOB, 8 }, { GPIOB, 9 },
};

static const pin_t s_ai_pin[AI_COUNT] =
{
    { GPIOC, 0 }, { GPIOC, 1 }, { GPIOC, 2 }, { GPIOC, 3 },
};
static const uint8_t s_ai_ch[AI_COUNT] = { 10, 11, 12, 13 };

static const pin_t s_ao_pin[AO_COUNT] =
{
    { GPIOA, 6 }, { GPIOA, 7 }, { GPIOB, 0 }, { GPIOB, 1 },     /* TIM3 CH1..CH4, AF2 */
};

static uint32_t s_di_raw;           /* last sample, active = 1, before invert */
static uint32_t s_di_stable;        /* debounced, before invert */
static uint32_t s_di_since[DI_COUNT];
static uint32_t s_do;
static uint32_t s_pulse_end[DO_COUNT];
static uint32_t s_pulse_on;         /* bit n: DO n ends a pulse at s_pulse_end[n] */
static uint16_t s_ai[AI_COUNT];
static uint16_t s_ai_acc[AI_COUNT];    /* filter state, 4 x the value */
static uint16_t s_ao[AO_COUNT];
static uint32_t s_events;
static uint8_t  s_ai_next;
static uint32_t s_ai_at;

/* ---- GPIO helpers ----------------------------------------------------------- */

static void pin_mode(const pin_t *p, uint32_t mode, uint32_t pull)
{
    uint32_t n = p->pin;

    p->port->MODER = (p->port->MODER & ~(3u << (n * 2))) | (mode << (n * 2));
    p->port->PUPDR = (p->port->PUPDR & ~(3u << (n * 2))) | (pull << (n * 2));
}

static void pin_af(const pin_t *p, uint32_t af)
{
    uint32_t n = p->pin;
    volatile uint32_t *afr = &p->port->AFR[n >> 3];

    *afr = (*afr & ~(0xFu << ((n & 7u) * 4))) | (af << ((n & 7u) * 4));
    pin_mode(p, 2u, 0u);
}

static void pin_out(const pin_t *p, bool high)
{
    GPIO_BSRR_WRITE(p->port, high ? (1u << p->pin) : (1u << (p->pin + 16u)));
}

static bool pin_in(const pin_t *p)
{
    return (p->port->IDR & (1u << p->pin)) != 0;
}

/* ---- init --------------------------------------------------------------------- */

void io_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR;

    /* outputs: level first, then output mode, so nothing glitches on */
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        bool on = g_settings.dout[i].power_on != 0;
        pin_out(&s_do_pin[i], on == (RELAY_ACTIVE_HIGH != 0));
        pin_mode(&s_do_pin[i], 1u, 0u);
        if (on)
        {
            s_do |= 1u << i;
        }
    }

    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        pin_mode(&s_di_pin[i], 0u, 1u);         /* input, pull-up */
    }

    /* ADC1: 12 bit, single conversion, 84 cycles sampling on our channels.
     * ADCCLK = APB2 80 MHz / 4 = 20 MHz (max 36). */
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        pin_mode(&s_ai_pin[i], 3u, 0u);         /* analog */
        if (s_ai_ch[i] >= 10u)
        {
            ADC1->SMPR1 |= 4u << ((s_ai_ch[i] - 10u) * 3u);
        }
    }
    ADC->CCR = (ADC->CCR & ~ADC_CCR_ADCPRE) | ADC_CCR_ADCPRE_0;
    ADC1->CR1 = 0;
    ADC1->CR2 = ADC_CR2_ADON;
    ADC1->SQR1 = 0;                             /* 1 conversion */

    /* TIM3 PWM mode 1 on CH1..CH4, preload on */
    for (uint8_t i = 0; i < AO_COUNT; i++)
    {
        pin_af(&s_ao_pin[i], 2u);
    }
    TIM3->PSC = 7u;                             /* 80 MHz / 8 = 10 MHz */
    TIM3->ARR = AO_MAX - 1u;                    /* 10 kHz */
    TIM3->CCMR1 = (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE |
                  (6u << TIM_CCMR1_OC2M_Pos) | TIM_CCMR1_OC2PE;
    TIM3->CCMR2 = (6u << TIM_CCMR2_OC3M_Pos) | TIM_CCMR2_OC3PE |
                  (6u << TIM_CCMR2_OC4M_Pos) | TIM_CCMR2_OC4PE;
    TIM3->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E | TIM_CCER_CC3E | TIM_CCER_CC4E;
    TIM3->CCR1 = TIM3->CCR2 = TIM3->CCR3 = TIM3->CCR4 = 0;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;

    /* first input state without events, actions or debounce delay */
    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        bool active = pin_in(&s_di_pin[i]) != (DI_ACTIVE_LOW != 0);
        if (active)
        {
            s_di_raw |= 1u << i;
        }
    }
    s_di_stable = s_di_raw;
}

/* ---- outputs ----------------------------------------------------------------- */

static void do_write(uint8_t n, bool on)
{
    uint32_t bit = 1u << n;

    pin_out(&s_do_pin[n], on == (RELAY_ACTIVE_HIGH != 0));
    if (((s_do & bit) != 0) != on)
    {
        s_do ^= bit;
        s_events |= EV_DO(n);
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
        default: break;
    }
}

static void di_poll(void)
{
    uint32_t now = millis();

    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        uint32_t bit = 1u << i;
        bool active = pin_in(&s_di_pin[i]) != (DI_ACTIVE_LOW != 0);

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
    return (uint16_t)((uint32_t)io_ai(n) * 3300u / AI_MAX_RAW);
}

static void ai_poll(void)
{
    uint8_t n = s_ai_next;

    if (ADC1->SR & ADC_SR_EOC)
    {
        uint16_t v = (uint16_t)ADC1->DR;
        /* low-pass, 1/4 of each new sample. Kept at 4x scale so it settles
         * on the exact value (a plain "old + (new - old) / 4" in integers
         * stops up to 3 counts short) */
        s_ai_acc[n] = (uint16_t)(s_ai_acc[n] - s_ai_acc[n] / 4u + v);
        s_ai[n] = (uint16_t)(s_ai_acc[n] / 4u);
        s_ai_next = (uint8_t)((n + 1u) % AI_COUNT);
    }
    else if ((millis() - s_ai_at) >= ADC_PERIOD_MS && !(ADC1->CR2 & ADC_CR2_SWSTART))
    {
        s_ai_at = millis();
        ADC1->SQR3 = s_ai_ch[s_ai_next];
        ADC1->CR2 |= ADC_CR2_SWSTART;
    }
}

uint16_t io_ao(uint8_t n)
{
    return (n < AO_COUNT) ? s_ao[n] : 0u;
}

void io_ao_set(uint8_t n, uint16_t v)
{
    volatile uint32_t *ccr[AO_COUNT] = { &TIM3->CCR1, &TIM3->CCR2, &TIM3->CCR3, &TIM3->CCR4 };

    if (n >= AO_COUNT)
    {
        return;
    }
    if (v > AO_MAX)
    {
        v = AO_MAX;
    }
    s_ao[n] = v;
    *ccr[n] = v;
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
}

uint32_t io_take_events(void)
{
    uint32_t e = s_events;

    s_events = 0;
    return e;
}
