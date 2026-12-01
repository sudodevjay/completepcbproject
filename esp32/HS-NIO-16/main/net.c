/**
  ******************************************************************************
  * @file    net.c
  * @brief   Socket plan + String channels. See net.h.
  ******************************************************************************
  */
#include "net.h"
#include "w5500.h"
#include "settings.h"
#include "cmd.h"
#include "http.h"
#include "mqtt.h"
#include "modbus.h"
#include "bacnet.h"
#include "tuya.h"

#define TCPC_RETRY_MS     5000u
#define TCPC_LOCAL_PORT   40001u
#define UDPC_LOCAL_PORT   40002u

_Static_assert(SOCK_UDPS == BACNET_SOCKET, "BACnet runs on the UDP server socket");

static line_t   s_tcps_line, s_tcpc_line;
static uint32_t s_tcpc_at;
static bool     s_tcpc_trying;
static bool     s_tcpc_ever;

/* ---- init -------------------------------------------------------------------- */

bool net_init(void)
{
    w5500_config_t cfg;

    for (uint8_t i = 0; i < 6; i++)
    {
        cfg.mac[i] = g_settings.mac[i];
    }
    for (uint8_t i = 0; i < 4; i++)
    {
        cfg.ip[i] = g_settings.ip[i];
        cfg.subnet[i] = g_settings.subnet[i];
        cfg.gateway[i] = g_settings.gateway[i];
    }
    cfg.dhcp = g_settings.dhcp_en != 0;
    return w5500_init(&cfg);
}

void net_link_down(void)
{
    for (uint8_t s = 0; s < W5500_SOCKETS; s++)
    {
        w5500_close(s);
    }
    http_reset();
    mqtt_reset();
    s_tcps_line.len = 0;
    s_tcpc_line.len = 0;
    s_tcpc_trying = false;
}

void net_link_up(void)
{
    /* connect the clients at once instead of after the first retry time */
    s_tcpc_at = millis() - TCPC_RETRY_MS;
    mqtt_reset();
    tuya_link_up();             /* SNTP, then the Tuya cloud login */
    if (g_settings.udps_en && g_settings.udps_proto == PROTO_BACNET_IP)
    {
        bacnet_link_up();       /* opens the socket, announces the device (I-Am) */
    }
}

/* ---- sending helpers ------------------------------------------------------------ */

static void tcp_send_cb(const char *s, uint16_t len, void *ctx)
{
    (void)w5500_send((uint8_t)(uintptr_t)ctx, (const uint8_t *)s, len);
}

/* ---- TCP server ----------------------------------------------------------------- */

static void tcps_poll(void)
{
    uint8_t rx[64];
    uint16_t n;

    if (!g_settings.tcps_en)
    {
        return;
    }
    w5500_serve(SOCK_TCPS, g_settings.tcps_port);
    if (!w5500_connected(SOCK_TCPS))
    {
        s_tcps_line.len = 0;
        return;
    }
    while ((n = w5500_recv(SOCK_TCPS, rx, sizeof(rx))) > 0)
    {
        cmd_feed(&s_tcps_line, rx, n, tcp_send_cb, (void *)(uintptr_t)SOCK_TCPS);
    }
}

/* ---- TCP client: connects to the configured server, retries every 5 s ---------- */

static void tcpc_poll(void)
{
    uint8_t rx[64];
    uint16_t n;
    uint8_t st;

    if (!g_settings.tcpc_en)
    {
        return;
    }
    st = w5500_status(SOCK_TCPC);

    if (st == W5500_SOCK_ESTABLISHED)
    {
        s_tcpc_trying = false;
        s_tcpc_ever = true;
        while ((n = w5500_recv(SOCK_TCPC, rx, sizeof(rx))) > 0)
        {
            cmd_feed(&s_tcpc_line, rx, n, tcp_send_cb, (void *)(uintptr_t)SOCK_TCPC);
        }
        return;
    }
    if (st == W5500_SOCK_CLOSE_WAIT)
    {
        w5500_close(SOCK_TCPC);
        return;
    }
    if (st == W5500_SOCK_CLOSED && (millis() - s_tcpc_at) >= TCPC_RETRY_MS)
    {
        s_tcpc_at = millis();
        s_tcpc_line.len = 0;
        s_tcpc_trying = w5500_tcp_connect(SOCK_TCPC, g_settings.tcpc_ip,
                                          g_settings.tcpc_port, TCPC_LOCAL_PORT);
    }
    else if (st != W5500_SOCK_CLOSED && s_tcpc_trying && (millis() - s_tcpc_at) >= TCPC_RETRY_MS)
    {
        w5500_close(SOCK_TCPC);     /* stuck in SYNSENT */
    }
}

/* ---- UDP server: String answers go back to the sender; or BACnet/IP ------------ */

static void udps_poll(void)
{
    static uint8_t rx[256];
    uint8_t ip[4];
    uint16_t port, n;

    if (!g_settings.udps_en)
    {
        return;
    }
    if (g_settings.udps_proto == PROTO_BACNET_IP)
    {
        bacnet_poll();
        return;
    }
    w5500_udp_serve(SOCK_UDPS, g_settings.udps_port);
    while ((n = w5500_udp_recv(SOCK_UDPS, rx, sizeof(rx) - 1u, ip, &port)) > 0)
    {
        char ans[96];
        sb_t sb;
        char *line = (char *)rx;

        rx[n] = '\0';
        /* one command per datagram; a trailing CR/LF is fine */
        while (n > 0 && (rx[n - 1] == '\r' || rx[n - 1] == '\n'))
        {
            rx[--n] = '\0';
        }
        sb_init(&sb, ans, sizeof(ans));
        cmd_exec(line, &sb);
        sb_str(&sb, "\r\n");
        (void)w5500_udp_send(SOCK_UDPS, ip, port, (const uint8_t *)ans, sb.len);
    }
}

/* ---- UDP client: events (and command answers) go to the configured peer -------- */

static void udpc_poll(void)
{
    static uint8_t rx[128];
    uint8_t ip[4];
    uint16_t port, n;

    if (!g_settings.udpc_en)
    {
        return;
    }
    w5500_udp_serve(SOCK_UDPC, UDPC_LOCAL_PORT);
    while ((n = w5500_udp_recv(SOCK_UDPC, rx, sizeof(rx) - 1u, ip, &port)) > 0)
    {
        char ans[96];
        sb_t sb;

        rx[n] = '\0';
        while (n > 0 && (rx[n - 1] == '\r' || rx[n - 1] == '\n'))
        {
            rx[--n] = '\0';
        }
        sb_init(&sb, ans, sizeof(ans));
        cmd_exec((char *)rx, &sb);
        sb_str(&sb, "\r\n");
        (void)w5500_udp_send(SOCK_UDPC, g_settings.udpc_ip, g_settings.udpc_port,
                             (const uint8_t *)ans, sb.len);
    }
}

/* ---- events --------------------------------------------------------------------- */

void net_events(uint32_t ev)
{
    char buf[512];
    sb_t sb;

    sb_init(&sb, buf, sizeof(buf));
    cmd_events(ev, &sb);

    if (sb.len > 0)
    {
        if (g_settings.tcps_en && w5500_connected(SOCK_TCPS))
        {
            (void)w5500_send(SOCK_TCPS, (const uint8_t *)buf, sb.len);
        }
        if (g_settings.tcpc_en && w5500_connected(SOCK_TCPC))
        {
            (void)w5500_send(SOCK_TCPC, (const uint8_t *)buf, sb.len);
        }
        if (g_settings.udpc_en && w5500_status(SOCK_UDPC) == W5500_SOCK_UDP)
        {
            (void)w5500_udp_send(SOCK_UDPC, g_settings.udpc_ip, g_settings.udpc_port,
                                 (const uint8_t *)buf, sb.len);
        }
    }
    mqtt_events(ev);
    tuya_events(ev);
}

/* ---- poll ------------------------------------------------------------------------ */

void net_poll(void)
{
    http_poll();
    tcps_poll();
    tcpc_poll();
    udps_poll();
    udpc_poll();
    mqtt_poll();
    modbus_tcp_poll();
}

const char *net_state(uint8_t sock)
{
    switch (sock)
    {
        case SOCK_TCPS:  if (!g_settings.tcps_en) return "off"; break;
        case SOCK_TCPC:  if (!g_settings.tcpc_en) return "off"; break;
        case SOCK_UDPS:  if (!g_settings.udps_en) return "off"; break;
        case SOCK_UDPC:  if (!g_settings.udpc_en) return "off"; break;
        case SOCK_MQTT:  if (!g_settings.mqtt_en) return "off"; return mqtt_state();
        case SOCK_MODBUS: if (!g_settings.mbt_en) return "off"; break;
        default: break;
    }
    switch (w5500_status(sock))
    {
        case W5500_SOCK_ESTABLISHED: return "connected";
        case W5500_SOCK_LISTEN:      return "listening";
        case W5500_SOCK_UDP:         return "open";
        case W5500_SOCK_CLOSED:      return (sock == SOCK_TCPC && s_tcpc_ever) ? "reconnecting" : "closed";
        default:                     return "connecting";
    }
}
