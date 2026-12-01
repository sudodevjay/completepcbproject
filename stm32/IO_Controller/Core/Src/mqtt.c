/**
  ******************************************************************************
  * @file    mqtt.c
  * @brief   MQTT 3.1.1 client. See mqtt.h.
  ******************************************************************************
  */
#include "mqtt.h"
#include "net.h"
#include "w5500.h"
#include "settings.h"
#include "cmd.h"
#include "io.h"
#include <string.h>

#define KEEPALIVE_S      60u
#define PING_MS          (KEEPALIVE_S * 1000u / 2u)
#define DEAD_MS          (KEEPALIVE_S * 1500u)
#define RETRY_MS         5000u
#define CONNACK_MS       5000u
#define STATUS_MS        60000u

typedef enum
{
    MQ_IDLE = 0,        /* waiting to (re)connect */
    MQ_TCP,             /* TCP connect started */
    MQ_CONNACK,         /* CONNECT sent */
    MQ_UP
} mq_state_t;

static mq_state_t s_st;
static uint32_t   s_at;             /* state entered */
static uint32_t   s_rx_at;          /* last packet from the broker */
static uint32_t   s_tx_at;          /* last packet to the broker */
static uint32_t   s_status_at;
static uint16_t   s_local_port = 41000;
static bool       s_refused;        /* CONNACK said no (bad user / password) */
static uint8_t    s_rx[512];
static uint16_t   s_rx_len;
static uint8_t    s_tx[512];

/* ---- packet building ---------------------------------------------------------- */

static uint16_t put_len(uint8_t *p, uint32_t len)
{
    uint16_t n = 0;

    do
    {
        uint8_t b = (uint8_t)(len % 128u);
        len /= 128u;
        if (len)
        {
            b |= 0x80;
        }
        p[n++] = b;
    } while (len);
    return n;
}

static uint16_t put_str(uint8_t *p, const char *s)
{
    uint16_t n = (uint16_t)strlen(s);

    p[0] = (uint8_t)(n >> 8);
    p[1] = (uint8_t)n;
    memcpy(p + 2, s, n);
    return (uint16_t)(n + 2u);
}

/* fixed header in front of a body already at s_tx + 5 */
static bool send_packet(uint8_t type, uint16_t body_len)
{
    uint8_t hdr[5];
    uint16_t h = 0;

    hdr[h++] = type;
    h = (uint16_t)(h + put_len(hdr + h, body_len));
    memcpy(s_tx + 5 - h, hdr, h);
    s_tx_at = millis();
    return w5500_send(SOCK_MQTT, s_tx + 5 - h, (uint16_t)(h + body_len));
}

static void send_connect(void)
{
    const settings_t *c = &g_settings;
    uint8_t *p = s_tx + 5;
    uint16_t n = 0;
    uint8_t flags = 0x02;           /* clean session */

    if (c->mqtt_user[0])
    {
        flags |= 0x80;
        if (c->mqtt_pass[0])
        {
            flags |= 0x40;
        }
    }
    n = (uint16_t)(n + put_str(p + n, "MQTT"));
    p[n++] = 4;                     /* protocol level 3.1.1 */
    p[n++] = flags;
    p[n++] = 0;
    p[n++] = KEEPALIVE_S;
    n = (uint16_t)(n + put_str(p + n, c->mqtt_client));
    if (flags & 0x80)
    {
        n = (uint16_t)(n + put_str(p + n, c->mqtt_user));
    }
    if (flags & 0x40)
    {
        n = (uint16_t)(n + put_str(p + n, c->mqtt_pass));
    }
    (void)send_packet(0x10, n);
}

static void send_subscribe(void)
{
    uint8_t *p = s_tx + 5;
    uint16_t n = 0;

    p[n++] = 0;
    p[n++] = 1;                     /* packet id */
    n = (uint16_t)(n + put_str(p + n, g_settings.mqtt_cmd));
    p[n++] = 0;                     /* QoS 0 */
    (void)send_packet(0x82, n);
}

static void publish(const char *topic, const char *payload, uint16_t plen, bool retain)
{
    uint8_t *p = s_tx + 5;
    uint16_t n;

    if (strlen(topic) + 2u + plen > sizeof(s_tx) - 5u)
    {
        return;
    }
    n = put_str(p, topic);
    memcpy(p + n, payload, plen);
    n = (uint16_t)(n + plen);
    (void)send_packet(retain ? 0x31 : 0x30, n);
}

static void publish_status(void)
{
    char buf[160];
    sb_t sb;

    sb_init(&sb, buf, sizeof(buf));
    cmd_status_json(&sb);
    publish(g_settings.mqtt_state, buf, sb.len, true);
    s_status_at = millis();
}

/* ---- receiving -------------------------------------------------------------------- */

static void on_publish(uint8_t flags, const uint8_t *p, uint32_t len)
{
    uint16_t tlen;
    uint8_t qos = (uint8_t)((flags >> 1) & 3u);
    char line[64];
    char ans[96];
    sb_t sb;
    uint32_t plen;

    if (len < 2)
    {
        return;
    }
    tlen = (uint16_t)((p[0] << 8) | p[1]);
    if (2u + tlen + (qos ? 2u : 0u) > len)
    {
        return;
    }
    if (qos)
    {
        /* PUBACK for QoS 1 (QoS 2 is not offered: the subscription is QoS 0) */
        uint8_t *b = s_tx + 5;
        b[0] = p[2 + tlen];
        b[1] = p[3 + tlen];
        (void)send_packet(0x40, 2);
    }

    p += 2u + tlen + (qos ? 2u : 0u);
    plen = len - 2u - tlen - (qos ? 2u : 0u);
    if (plen >= sizeof(line))
    {
        plen = sizeof(line) - 1u;
    }
    memcpy(line, p, plen);
    line[plen] = '\0';
    while (plen > 0 && (line[plen - 1] == '\r' || line[plen - 1] == '\n'))
    {
        line[--plen] = '\0';
    }

    sb_init(&sb, ans, sizeof(ans));
    cmd_exec(line, &sb);
    publish_status();
}

/* one whole packet: type byte, body */
static void on_packet(uint8_t type, const uint8_t *body, uint32_t len)
{
    s_rx_at = millis();

    switch (type >> 4)
    {
        case 2:     /* CONNACK */
            if (s_st == MQ_CONNACK && len >= 2 && body[1] == 0)
            {
                s_st = MQ_UP;
                s_refused = false;
                send_subscribe();
                publish_status();
            }
            else if (s_st == MQ_CONNACK)
            {
                s_refused = true;
                w5500_close(SOCK_MQTT);
                s_st = MQ_IDLE;
                s_at = millis();
            }
            break;

        case 3:     /* PUBLISH */
            if (s_st == MQ_UP)
            {
                on_publish(type & 0x0F, body, len);
            }
            break;

        default:    /* SUBACK, PINGRESP, PUBACK ... nothing to do */
            break;
    }
}

static void rx_poll(void)
{
    uint16_t n = w5500_recv(SOCK_MQTT, s_rx + s_rx_len, (uint16_t)(sizeof(s_rx) - s_rx_len));

    s_rx_len = (uint16_t)(s_rx_len + n);

    while (s_rx_len >= 2)
    {
        uint32_t len = 0, mul = 1;
        uint16_t h = 1;

        /* remaining length: 1..4 bytes, 7 bits each */
        for (;;)
        {
            if (h >= s_rx_len)
            {
                return;             /* length not complete yet */
            }
            len += (uint32_t)(s_rx[h] & 0x7F) * mul;
            mul *= 128u;
            if (!(s_rx[h++] & 0x80))
            {
                break;
            }
            if (h > 4)
            {
                s_rx_len = 0;       /* garbage */
                w5500_close(SOCK_MQTT);
                return;
            }
        }
        if (h + len > sizeof(s_rx))
        {
            s_rx_len = 0;           /* bigger than we take: give up on this connection */
            w5500_close(SOCK_MQTT);
            return;
        }
        if (h + len > s_rx_len)
        {
            return;                 /* wait for the rest */
        }
        on_packet(s_rx[0], s_rx + h, len);
        s_rx_len = (uint16_t)(s_rx_len - (h + len));
        memmove(s_rx, s_rx + h + len, s_rx_len);
    }
}

/* ---- public --------------------------------------------------------------------- */

void mqtt_reset(void)
{
    s_st = MQ_IDLE;
    s_at = millis() - RETRY_MS;     /* connect again at once */
    s_rx_len = 0;
}

void mqtt_poll(void)
{
    uint32_t now = millis();
    uint8_t st;

    if (!g_settings.mqtt_en)
    {
        return;
    }
    st = w5500_status(SOCK_MQTT);

    switch (s_st)
    {
        case MQ_IDLE:
            if ((now - s_at) >= RETRY_MS)
            {
                s_at = now;
                s_rx_len = 0;
                s_local_port = (uint16_t)((s_local_port >= 41999u) ? 41000u : s_local_port + 1u);
                if (w5500_tcp_connect(SOCK_MQTT, g_settings.mqtt_ip, g_settings.mqtt_port, s_local_port))
                {
                    s_st = MQ_TCP;
                }
            }
            break;

        case MQ_TCP:
            if (st == W5500_SOCK_ESTABLISHED)
            {
                send_connect();
                s_st = MQ_CONNACK;
                s_at = now;
                s_rx_at = now;
            }
            else if (st == W5500_SOCK_CLOSED || (now - s_at) >= RETRY_MS)
            {
                w5500_close(SOCK_MQTT);
                s_st = MQ_IDLE;
                s_at = now;
            }
            break;

        case MQ_CONNACK:
        case MQ_UP:
            if (st != W5500_SOCK_ESTABLISHED)
            {
                w5500_close(SOCK_MQTT);
                s_st = MQ_IDLE;
                s_at = now;
                break;
            }
            rx_poll();
            if (s_st == MQ_CONNACK && (now - s_at) >= CONNACK_MS)
            {
                w5500_close(SOCK_MQTT);
                s_st = MQ_IDLE;
                s_at = now;
            }
            else if (s_st == MQ_UP)
            {
                if ((now - s_rx_at) >= DEAD_MS)
                {
                    w5500_close(SOCK_MQTT);         /* broker silent: reconnect */
                    s_st = MQ_IDLE;
                    s_at = now;
                }
                else if ((now - s_status_at) >= STATUS_MS)
                {
                    publish_status();
                }
                else if ((now - s_tx_at) >= PING_MS)
                {
                    (void)send_packet(0xC0, 0);    /* PINGREQ */
                }
            }
            break;
    }
}

void mqtt_events(uint32_t ev)
{
    if (s_st == MQ_UP && g_settings.mqtt_en && (ev & (EV_DI_ANY | EV_DO_ANY)))
    {
        publish_status();
    }
}

const char *mqtt_state(void)
{
    switch (s_st)
    {
        case MQ_UP:      return "connected";
        case MQ_CONNACK: return "logging in";
        case MQ_TCP:     return "connecting";
        default:         return s_refused ? "refused (user/password?)" : "waiting";
    }
}
