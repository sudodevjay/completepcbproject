/* PC simulator of the HS-NIO-16 (ESP32-S3 / KC868-A16 v3 firmware).
 *
 * Runs the firmware's own modules on Windows, compiled unchanged:
 *   settings, eeprom (NVS), io (PCF8574 + ADC), rs485 (UART), sock (sockets),
 *   cmd, http, net, mqtt, modbus, bacnet
 * What stands in for the hardware (sim/stub headers + sim_hw.c):
 *   Ethernet  -> Windows sockets on 127.0.0.1 (80 -> 8080, 502 -> 1502),
 *                through the firmware's own sock.c (lwIP calls -> Winsock)
 *   NVS       -> file sim_nvs.bin
 *   PCF8574   -> sim_hw.c (inputs from the test port, outputs readable there)
 *   RS485     -> TCP 127.0.0.1:15485
 *   test port -> TCP 127.0.0.1:19000, text commands:
 *                  DI <1..16> <0|1>      drive an input (1 = active)
 *                  AI <1..4> <0..4095>   analog input value
 *                  I2C <0|1>             1 = expanders stop answering
 *                  PINS?                 -> DO=<16 x 0/1, DO1 first> as the
 *                                           output expanders hold them
 * Not here: eth.c (esp_eth / W5500 start), tuya.c (needs the Tuya cloud),
 * main.c (same loop as below) - those need the board.
 * A firmware restart (esp_restart) restarts this program.
 */
#include <winsock2.h>
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "main.h"
#include "sim.h"
#include "settings.h"
#include "eeprom.h"
#include "io.h"
#include "net.h"
#include "rs485.h"
#include "bacnet.h"
#include "tuya.h"
#include "w5500.h"

static char        **s_argv;
static LARGE_INTEGER s_freq, s_t0;
static SOCKET        s_ctl_ls = INVALID_SOCKET, s_ctl = INVALID_SOCKET, s_rs_ls = INVALID_SOCKET;
static w5500_config_t s_cfg;

/* ------------------------------------------------------------------ time / restart */

int64_t esp_timer_get_time(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (int64_t)((t.QuadPart - s_t0.QuadPart) * 1000000 / s_freq.QuadPart);
}

void esp_restart(void)
{
    printf("[sim] ---- firmware restart ----\n");
    fflush(stdout);
    w5500_close_all();
    if (s_ctl != INVALID_SOCKET) closesocket(s_ctl);
    if (s_ctl_ls != INVALID_SOCKET) closesocket(s_ctl_ls);
    if (sim_rs != INVALID_SOCKET) closesocket(sim_rs);
    if (s_rs_ls != INVALID_SOCKET) closesocket(s_rs_ls);
    WSACleanup();
    Sleep(200);
    _execv(s_argv[0], (const char *const *)s_argv);
    exit(0);
}

/* ------------------------------------------------------------------ Ethernet (eth.c) */

uint16_t sim_port(uint16_t p)
{
    return (p == 80) ? 8080 : (p == 502) ? 1502 : p;
}

bool w5500_init(const w5500_config_t *cfg)
{
    s_cfg = *cfg;
    return true;
}

bool w5500_link_up(void)
{
    return true;
}

void w5500_current_ip(uint8_t ip[4], uint8_t subnet[4], uint8_t gateway[4])
{
    memcpy(ip, s_cfg.ip, 4);            /* what the web page shows */
    memcpy(subnet, s_cfg.subnet, 4);
    memcpy(gateway, s_cfg.gateway, 4);
}

void w5500_broadcast_ip(uint8_t ip[4])
{
    static const uint8_t lo[4] = { 127, 0, 0, 1 };  /* "broadcasts" stay on this PC */
    memcpy(ip, lo, 4);
}

/* ------------------------------------------------------------------ Tuya (tuya.c needs the cloud) */

void tuya_init(void) {}
void tuya_link_up(void) {}
void tuya_poll(void) {}
void tuya_events(uint32_t ev) { (void)ev; }
const char *tuya_state(void) { return g_settings.tuya_en ? "not in the simulator" : "off"; }
bool tuya_time_ok(void) { return false; }
const char *tuya_bind_url(void) { return ""; }
bool tuya_bind_svg(sb_t *out) { (void)out; return false; }

/* ------------------------------------------------------------------ test port + RS485 line */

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

static void rs485_line(void)
{
    char buf[256];
    int r;

    accept_one(s_rs_ls, &sim_rs);
    if (sim_rs == INVALID_SOCKET)
    {
        return;
    }
    r = recv(sim_rs, buf, sizeof(buf), 0);
    if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK))
    {
        closesocket(sim_rs);
        sim_rs = INVALID_SOCKET;
        return;
    }
    if (r > 0)
    {
        sim_uart_rx((const uint8_t *)buf, r);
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
        int n, v;
        char out[64];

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
        if (sscanf(line, "DI %d %d", &n, &v) == 2 && n >= 1 && n <= (int)DI_COUNT)
        {
            sim_di = (uint16_t)(v ? (sim_di | (1u << (n - 1))) : (sim_di & ~(1u << (n - 1))));
            ctl_reply("OK\n");
        }
        else if (sscanf(line, "AI %d %d", &n, &v) == 2 && n >= 1 && n <= (int)AI_COUNT && v >= 0 && v <= 4095)
        {
            sim_ai[n - 1] = (uint16_t)v;
            ctl_reply("OK\n");
        }
        else if (sscanf(line, "I2C %d", &v) == 1)
        {
            sim_i2c_fail = v;
            ctl_reply("OK\n");
        }
        else if (strcmp(line, "PINS?") == 0)
        {
            char dos[DO_COUNT + 1];
            for (uint8_t i = 0; i < DO_COUNT; i++)
            {
                bool low = ((sim_pcf_out[i / 8u] >> (i % 8u)) & 1u) == 0;
                dos[i] = low ? '1' : '0';       /* bit low = output on */
            }
            dos[DO_COUNT] = '\0';
            snprintf(out, sizeof(out), "DO=%s\n", dos);
            ctl_reply(out);
        }
        else
        {
            ctl_reply("ERR\n");
        }
    }
    if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK))
    {
        closesocket(s_ctl);
        s_ctl = INVALID_SOCKET;
    }
}

/* ------------------------------------------------------------------ main (= app_main) */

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

    s_ctl_ls = listen_on(19000);
    s_rs_ls = listen_on(15485);
    printf("[sim] HS-NIO-16 simulator: web http://127.0.0.1:8080/  test port :19000  RS485 :15485\n");

    (void)eeprom_init();
    printf("[sim] settings %s\n", settings_load() ? "loaded from sim_nvs.bin" : "= factory defaults");
    io_init();
    rs485_init();
    bacnet_init();
    tuya_init();
    (void)net_init();

    for (;;)
    {
        uint32_t ev;

        io_poll();
        rs485_line();
        rs485_poll();
        tuya_poll();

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
