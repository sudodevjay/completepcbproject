/* PC simulator of the IO controller.
 *
 * Runs the firmware's own modules (io, cmd, http, net, mqtt, modbus, bacnet,
 * rs485, settings) on Windows. What stands in for the hardware:
 *   W5500    -> sim_w5500.c, sockets on 127.0.0.1 (80 -> 8080, 502 -> 1502)
 *   EEPROM   -> sim_eeprom.c, file sim_eeprom.bin
 *   pins     -> the GPIO / ADC / TIM3 / USART6 registers in RAM (sim_p);
 *               this file plays the hardware around them
 *   RS485    -> TCP 127.0.0.1:15485 (bytes in = RX line, bytes out = TX line)
 *   test pins-> TCP 127.0.0.1:19000, text commands:
 *                 DI <1..8> <0|1>     drive an input (1 = active)
 *                 AI <1..4> <0..4095> analog input value
 *                 PINS?               -> DO=<pin levels DO1..4> PWM=<CCR1..4> DE=<PC8>
 * A firmware restart (NVIC_SystemReset) restarts this program.
 * Not covered here: the register-level drivers (w5500.c, eeprom.c, i2c3.c,
 * spi1.c) and main.c's clock setup - those need the board.
 */
#include <winsock2.h>
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "main.h"
#include "settings.h"
#include "eeprom.h"
#include "io.h"
#include "net.h"
#include "rs485.h"
#include "bacnet.h"
#include "w5500.h"

sim_periph_t   sim_p;
DWT_Type       sim_dwt;
CoreDebug_Type sim_coredebug;
uint32_t       SystemCoreClock = 80000000u;

void USART6_IRQHandler(void);
void sim_w5500_shutdown(void);

static char        **s_argv;
static LARGE_INTEGER s_freq, s_t0;
static bool          s_di[DI_COUNT];
static uint16_t      s_ai[AI_COUNT];

/* same pins as io.c / main.h */
static GPIO_TypeDef *const s_di_port[DI_COUNT] = { GPIOA, GPIOB, GPIOB, GPIOB, GPIOB, GPIOC, GPIOC, GPIOC };
static const uint8_t       s_di_pin[DI_COUNT]  = { 1, 12, 13, 14, 15, 10, 11, 12 };
static GPIO_TypeDef *const s_do_port[DO_COUNT] = { GPIOA, GPIOA, GPIOB, GPIOB };
static const uint8_t       s_do_pin[DO_COUNT]  = { 12, 11, 8, 9 };

/* ------------------------------------------------------------------ time */

static uint64_t us_now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (uint64_t)((t.QuadPart - s_t0.QuadPart) * 1000000 / s_freq.QuadPart);
}

uint32_t millis(void)
{
    return (uint32_t)(us_now() / 1000u);
}

static void tick(void)
{
    sim_dwt.CYCCNT = (uint32_t)(us_now() * 80u);    /* 80 MHz core */
}

/* ------------------------------------------------------------- core stubs */

void NVIC_SetPriority(IRQn_Type irq, uint32_t prio) { (void)irq; (void)prio; }
void NVIC_EnableIRQ(IRQn_Type irq) { (void)irq; }
uint32_t SysTick_Config(uint32_t ticks) { (void)ticks; return 0; }

static SOCKET s_ctl_ls = INVALID_SOCKET, s_ctl = INVALID_SOCKET;
static SOCKET s_rs_ls = INVALID_SOCKET, s_rs = INVALID_SOCKET;

void NVIC_SystemReset(void)
{
    printf("[sim] ---- firmware restart ----\n");
    fflush(stdout);
    sim_w5500_shutdown();
    if (s_ctl != INVALID_SOCKET) closesocket(s_ctl);
    if (s_ctl_ls != INVALID_SOCKET) closesocket(s_ctl_ls);
    if (s_rs != INVALID_SOCKET) closesocket(s_rs);
    if (s_rs_ls != INVALID_SOCKET) closesocket(s_rs_ls);
    WSACleanup();
    Sleep(200);
    _execv(s_argv[0], (const char *const *)s_argv);
    exit(0);
}

/* ------------------------------------------------------- pin / UART hooks */

void sim_bsrr(GPIO_TypeDef *port, uint32_t v)
{
    port->ODR = (port->ODR | (v & 0xFFFFu)) & ~(v >> 16);
}

void sim_uart6_put(uint8_t b)
{
    if (s_rs != INVALID_SOCKET)
    {
        send(s_rs, (const char *)&b, 1, 0);
    }
}

/* ---------------------------------------------------------------- hardware */

static void inputs_to_pins(void)
{
    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        uint32_t bit = 1u << s_di_pin[i];
        /* pull-up: idle high; an active input pulls the pin low */
        if (s_di[i])
        {
            s_di_port[i]->IDR &= ~bit;
        }
        else
        {
            s_di_port[i]->IDR |= bit;
        }
    }
}

/* ADC: a started conversion completes at once with the value of its channel */
static void adc_convert(void)
{
    if (ADC1->CR2 & ADC_CR2_SWSTART)
    {
        uint32_t ch = ADC1->SQR3 & 0x1Fu;
        ADC1->DR = (ch >= 10u && ch < 10u + AI_COUNT) ? s_ai[ch - 10u] : 0u;
        ADC1->SR |= ADC_SR_EOC;
        ADC1->CR2 &= ~ADC_CR2_SWSTART;
    }
}

static SOCKET listen_on(uint16_t port)
{
    struct sockaddr_in a;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    u_long on = 1;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 1) != 0)
    {
        printf("[sim] cannot listen on %u\n", port);
        closesocket(s);
        return INVALID_SOCKET;
    }
    ioctlsocket(s, FIONBIO, &on);
    return s;
}

static void accept_one(SOCKET ls, SOCKET *c)
{
    SOCKET n;
    u_long on = 1;

    if (ls == INVALID_SOCKET)
    {
        return;
    }
    n = accept(ls, NULL, NULL);
    if (n != INVALID_SOCKET)
    {
        BOOL nd = TRUE;
        if (*c != INVALID_SOCKET)
        {
            closesocket(*c);
        }
        ioctlsocket(n, FIONBIO, &on);
        setsockopt(n, IPPROTO_TCP, TCP_NODELAY, (const char *)&nd, sizeof(nd));
        *c = n;
    }
}

/* RS485 line: bytes from the TCP client arrive on USART6 RX (interrupt) */
static void rs485_line(void)
{
    char buf[256];
    int r;

    accept_one(s_rs_ls, &s_rs);
    if (s_rs == INVALID_SOCKET)
    {
        return;
    }
    r = recv(s_rs, buf, sizeof(buf), 0);
    if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK))
    {
        closesocket(s_rs);
        s_rs = INVALID_SOCKET;
        return;
    }
    for (int i = 0; i < r; i++)
    {
        tick();
        USART6->DR = (uint8_t)buf[i];
        USART6->SR |= USART_SR_RXNE;
        USART6_IRQHandler();
        USART6->SR &= ~USART_SR_RXNE;
    }
}

static void ctl_reply(const char *s)
{
    send(s_ctl, s, (int)strlen(s), 0);
}

static void control(void)
{
    static char line[64];
    static int len;
    char c;
    int r;

    accept_one(s_ctl_ls, &s_ctl);
    if (s_ctl == INVALID_SOCKET)
    {
        return;
    }
    while ((r = recv(s_ctl, &c, 1, 0)) == 1)
    {
        if (c == '\r')
        {
            continue;
        }
        if (c != '\n')
        {
            if (len < (int)sizeof(line) - 1) line[len++] = c;
            continue;
        }
        line[len] = '\0';
        len = 0;
        {
            int n, v;
            char out[128];
            if (sscanf(line, "DI %d %d", &n, &v) == 2 && n >= 1 && n <= (int)DI_COUNT)
            {
                s_di[n - 1] = v != 0;
                ctl_reply("OK\n");
            }
            else if (sscanf(line, "AI %d %d", &n, &v) == 2 && n >= 1 && n <= (int)AI_COUNT && v >= 0 && v <= 4095)
            {
                s_ai[n - 1] = (uint16_t)v;
                ctl_reply("OK\n");
            }
            else if (strcmp(line, "PINS?") == 0)
            {
                char dos[DO_COUNT + 1];
                for (uint8_t i = 0; i < DO_COUNT; i++)
                {
                    bool high = (s_do_port[i]->ODR >> s_do_pin[i]) & 1u;
                    dos[i] = (high == (RELAY_ACTIVE_HIGH != 0)) ? '1' : '0';
                }
                dos[DO_COUNT] = '\0';
                snprintf(out, sizeof(out), "DO=%s PWM=%lu,%lu,%lu,%lu DE=%lu\n", dos,
                         (unsigned long)TIM3->CCR1, (unsigned long)TIM3->CCR2,
                         (unsigned long)TIM3->CCR3, (unsigned long)TIM3->CCR4,
                         (unsigned long)((GPIOC->ODR >> 8) & 1u));
                ctl_reply(out);
            }
            else
            {
                ctl_reply("ERR\n");
            }
        }
    }
    if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK))
    {
        closesocket(s_ctl);
        s_ctl = INVALID_SOCKET;
    }
}

/* ------------------------------------------------------------------- main */

int main(int argc, char **argv)
{
    WSADATA wsa;
    bool link = false, link_was = false;

    (void)argc;
    s_argv = argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    QueryPerformanceFrequency(&s_freq);
    QueryPerformanceCounter(&s_t0);
    WSAStartup(MAKEWORD(2, 2), &wsa);
    timeBeginPeriod(1);

    /* reset state of the registers the firmware reads */
    GPIOA->IDR = GPIOB->IDR = GPIOC->IDR = 0xFFFFu;
    USART6->SR = USART_SR_TXE | USART_SR_TC;

    s_ctl_ls = listen_on(19000);
    s_rs_ls = listen_on(15485);
    printf("[sim] IO controller simulator: web http://127.0.0.1:8080/  test pins :19000  RS485 :15485\n");

    /* the start-up of main.c, without the clock / SPI / I2C hardware */
    (void)eeprom_init();
    printf("[sim] settings %s\n", settings_load() ? "loaded from EEPROM file" : "= factory defaults");
    inputs_to_pins();
    io_init();
    rs485_init();
    bacnet_init();
    (void)net_init();

    for (;;)
    {
        uint32_t ev;

        tick();
        inputs_to_pins();
        adc_convert();
        io_poll();
        ADC1->SR &= ~ADC_SR_EOC;        /* io_poll read DR, which clears EOC */
        rs485_line();
        rs485_poll();

        link = w5500_link_up();
        if (link && !link_was)
        {
            net_link_up();
        }
        link_was = link;
        net_poll();

        ev = io_take_events();
        if (ev)
        {
            rs485_events(ev);
            net_events(ev);
        }
        control();
        Sleep(1);
    }
}
