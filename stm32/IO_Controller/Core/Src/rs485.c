/**
  ******************************************************************************
  * @file    rs485.c
  * @brief   See rs485.h. Register level (RM0368 ch. 19, USART).
  *
  * USART6 is on APB2 (80 MHz). Oversampling by 16: BRR = fCK / baud, the low
  * 4 bits being the fraction, so the plain division rounded gives BRR.
  * Parity: the parity bit counts as a data bit, so 8 data + parity needs the
  * 9-bit word length (M = 1).
  *
  * Modbus RTU frames end with a gap of 3.5 characters (fixed 1.75 ms above
  * 19200 baud, Modbus over serial line spec 2.5.1.1).
  ******************************************************************************
  */
#include "rs485.h"
#include "settings.h"
#include "modbus.h"
#include "cmd.h"
#include "util.h"
#include <string.h>

#define RX_SIZE     256u
#define FRAME_MAX   256u

static volatile uint8_t  s_rx[RX_SIZE];
static volatile uint16_t s_head;            /* written by the interrupt */
static uint16_t          s_tail;
static volatile uint32_t s_last_rx_cyc;     /* DWT time of the last byte */
static uint32_t          s_gap_cycles;      /* frame gap in CPU cycles */
static bool              s_on;

static uint8_t  s_frame[FRAME_MAX];
static uint16_t s_frame_len;
static line_t   s_line;

/* ---- low level ---------------------------------------------------------------- */

static void de(bool tx)
{
    GPIO_BSRR_WRITE(RS485_DE_GPIO_Port, tx ? RS485_DE_Pin : (RS485_DE_Pin << 16));
}

void USART6_IRQHandler(void)
{
    uint32_t sr = USART6->SR;

    if (sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE))
    {
        uint8_t b = (uint8_t)USART6->DR;    /* reading DR also clears the error flags */
        uint16_t next = (uint16_t)((s_head + 1u) % RX_SIZE);

        if (!(sr & (USART_SR_FE | USART_SR_PE)) && next != s_tail)
        {
            s_rx[s_head] = b;
            s_head = next;
        }
        s_last_rx_cyc = DWT->CYCCNT;
    }
}

static void tx(const uint8_t *p, uint16_t n)
{
    de(true);
    while (n--)
    {
        while (!(USART6->SR & USART_SR_TXE))
        {
        }
        USART6_PUT(*p++);
    }
    while (!(USART6->SR & USART_SR_TC))
    {
    }
    de(false);
}

static void tx_cb(const char *s, uint16_t len, void *ctx)
{
    (void)ctx;
    tx((const uint8_t *)s, len);
}

static bool rx_byte(uint8_t *b)
{
    if (s_tail == s_head)
    {
        return false;
    }
    *b = s_rx[s_tail];
    s_tail = (uint16_t)((s_tail + 1u) % RX_SIZE);
    return true;
}

/* ---- init ----------------------------------------------------------------------- */

void rs485_init(void)
{
    const settings_t *c = &g_settings;
    uint32_t cr1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    uint32_t char_bits, gap_us;

    s_on = c->rs_en != 0;
    if (!s_on)
    {
        return;
    }

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
    RCC->APB2ENR |= RCC_APB2ENR_USART6EN;
    (void)RCC->APB2ENR;

    /* PC6 TX, PC7 RX: AF8; RX with pull-up so an open line reads idle */
    GPIOC->AFR[0] = (GPIOC->AFR[0] & ~((0xFu << 24) | (0xFu << 28))) | (8u << 24) | (8u << 28);
    GPIOC->MODER  = (GPIOC->MODER & ~((3u << 12) | (3u << 14))) | (2u << 12) | (2u << 14);
    GPIOC->PUPDR  = (GPIOC->PUPDR & ~(3u << 14)) | (1u << 14);
    /* PC8 DE: output, low = receive */
    de(false);
    GPIOC->MODER  = (GPIOC->MODER & ~(3u << 16)) | (1u << 16);

    USART6->CR1 = 0;
    USART6->BRR = (SystemCoreClock + c->rs_baud / 2u) / c->rs_baud;     /* APB2 = SYSCLK */
    if (c->rs_parity)
    {
        cr1 |= USART_CR1_M | USART_CR1_PCE | ((c->rs_parity == 2u) ? USART_CR1_PS : 0u);
    }
    USART6->CR2 = (c->rs_stop == 2u) ? USART_CR2_STOP_1 : 0u;
    USART6->CR3 = 0;
    USART6->CR1 = cr1;

    /* 3.5 characters; 1.75 ms fixed above 19200 baud */
    char_bits = 1u + 8u + (c->rs_parity ? 1u : 0u) + c->rs_stop;
    gap_us = (c->rs_baud > 19200u) ? 1750u : (35u * char_bits * 100000u) / c->rs_baud;
    s_gap_cycles = gap_us * (SystemCoreClock / 1000000u);

    /* the DWT cycle counter times the gap (w5500.c starts it too) */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    NVIC_SetPriority(USART6_IRQn, 1);
    NVIC_EnableIRQ(USART6_IRQn);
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
    uint8_t b;

    while (rx_byte(&b))
    {
        if (s_frame_len < FRAME_MAX)
        {
            s_frame[s_frame_len++] = b;
        }
    }
    if (s_frame_len > 0 && (DWT->CYCCNT - s_last_rx_cyc) >= s_gap_cycles && s_tail == s_head)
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
        uint8_t buf[32];
        uint16_t n = 0;

        while (n < sizeof(buf) && rx_byte(&buf[n]))
        {
            n++;
        }
        if (n)
        {
            cmd_feed(&s_line, buf, n, tx_cb, NULL);
        }
    }
}

void rs485_events(uint32_t ev)
{
    char buf[200];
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
