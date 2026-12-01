/**
  ******************************************************************************
  * @file    settings.c
  * @brief   Settings in NVS (eeprom.c) + the field table. See settings.h.
  ******************************************************************************
  */
#include "settings.h"
#include "eeprom.h"
#include "esp_mac.h"
#include <stdio.h>
#include <stddef.h>
#include <string.h>

#define SETTINGS_ADDR    0x0000u
#define SETTINGS_MAGIC   0x4E494F32u        /* "NIO2"; change when settings_t changes */

settings_t g_settings;

/* ---- field table ----------------------------------------------------------- */

#define FLD(k, t, g, m, lo, hi) \
    { k, t, g, (uint16_t)offsetof(settings_t, m), (uint16_t)sizeof(((settings_t *)0)->m), lo, hi }

#define DI_FIELDS(n) \
    FLD("di" #n "_name",   F_STR,  G_LIVE, di[n - 1].name,     0, 0), \
    FLD("di" #n "_invert", F_BOOL, G_LIVE, di[n - 1].invert,   0, 1), \
    FLD("di" #n "_action", F_U8,   G_LIVE, di[n - 1].action,   0, DI_ACT_MAX), \
    FLD("di" #n "_target", F_U8,   G_LIVE, di[n - 1].target,   1, DO_COUNT), \
    FLD("di" #n "_report", F_BOOL, G_LIVE, di[n - 1].report,   0, 1), \
    FLD("di" #n "_pulse",  F_U16,  G_LIVE, di[n - 1].pulse_ms, 10, 60000)

#define DO_FIELDS(n) \
    FLD("do" #n "_name",   F_STR,  G_LIVE, dout[n - 1].name,     0, 0), \
    FLD("do" #n "_poweron", F_U8,   G_LIVE, dout[n - 1].power_on, 0, DO_PWR_LAST)

#define AI_FIELDS(n)     FLD("ai" #n "_name",   F_STR,  G_LIVE, ai[n - 1].name,     0, 0),     FLD("ai" #n "_unit",   F_STR,  G_LIVE, ai[n - 1].unit,     0, 0),     FLD("ai" #n "_scale",  F_U16,  G_LIVE, ai[n - 1].scale,    1, 65535)

const field_t settings_fields[] =
{
    FLD("dev_name",     F_STR,  G_REBOOT, dev_name,     1, 0),
    FLD("mac",          F_MAC,  G_REBOOT, mac,          0, 0),
    FLD("ip",           F_IP,   G_REBOOT, ip,           0, 0),
    FLD("subnet",       F_IP,   G_REBOOT, subnet,       0, 0),
    FLD("gateway",      F_IP,   G_REBOOT, gateway,      0, 0),
    FLD("dhcp_en",      F_BOOL, G_REBOOT, dhcp_en,      0, 1),

    FLD("http_en",      F_BOOL, G_REBOOT, http_en,      0, 1),
    FLD("http_secret",  F_STR,  G_REBOOT, http_secret,  0, 0),

    FLD("tcps_en",      F_BOOL, G_REBOOT, tcps_en,      0, 1),
    FLD("tcps_proto",   F_U8,   G_REBOOT, tcps_proto,   0, 0),
    FLD("tcps_port",    F_U16,  G_REBOOT, tcps_port,    1, 65535),

    FLD("tcpc_en",      F_BOOL, G_REBOOT, tcpc_en,      0, 1),
    FLD("tcpc_proto",   F_U8,   G_REBOOT, tcpc_proto,   0, 0),
    FLD("tcpc_ip",      F_IP,   G_REBOOT, tcpc_ip,      0, 0),
    FLD("tcpc_port",    F_U16,  G_REBOOT, tcpc_port,    1, 65535),

    FLD("udps_en",      F_BOOL, G_REBOOT, udps_en,      0, 1),
    FLD("udps_proto",   F_U8,   G_REBOOT, udps_proto,   0, 1),
    FLD("udps_port",    F_U16,  G_REBOOT, udps_port,    1, 65535),

    FLD("udpc_en",      F_BOOL, G_REBOOT, udpc_en,      0, 1),
    FLD("udpc_proto",   F_U8,   G_REBOOT, udpc_proto,   0, 0),
    FLD("udpc_ip",      F_IP,   G_REBOOT, udpc_ip,      0, 0),
    FLD("udpc_port",    F_U16,  G_REBOOT, udpc_port,    1, 65535),

    FLD("mqtt_en",      F_BOOL, G_REBOOT, mqtt_en,      0, 1),
    FLD("mqtt_ip",      F_IP,   G_REBOOT, mqtt_ip,      0, 0),
    FLD("mqtt_port",    F_U16,  G_REBOOT, mqtt_port,    1, 65535),
    FLD("mqtt_user",    F_STR,  G_REBOOT, mqtt_user,    0, 0),
    FLD("mqtt_pass",    F_STR,  G_SECRET, mqtt_pass,    0, 0),
    FLD("mqtt_client",  F_STR,  G_REBOOT, mqtt_client,  1, 0),
    FLD("mqtt_state",   F_STR,  G_REBOOT, mqtt_state,   1, 0),
    FLD("mqtt_cmd",     F_STR,  G_REBOOT, mqtt_cmd,     1, 0),

    FLD("mbt_en",       F_BOOL, G_REBOOT, mbt_en,       0, 1),
    FLD("mbt_port",     F_U16,  G_REBOOT, mbt_port,     1, 65535),

    FLD("rs_en",        F_BOOL, G_REBOOT, rs_en,        0, 1),
    FLD("rs_proto",     F_U8,   G_REBOOT, rs_proto,     0, 1),
    FLD("rs_addr",      F_U8,   G_REBOOT, rs_addr,      1, 247),
    FLD("rs_baud",      F_U32,  G_REBOOT, rs_baud,      1200, 921600),
    FLD("rs_stop",      F_U8,   G_REBOOT, rs_stop,      1, 2),
    FLD("rs_parity",    F_U8,   G_REBOOT, rs_parity,    0, 2),

    FLD("tuya_en",      F_BOOL, G_REBOOT, tuya_en,      0, 1),
    FLD("tuya_region",  F_U8,   G_REBOOT, tuya_region,  0, 6),
    FLD("tuya_pid",     F_STR,  G_REBOOT, tuya_pid,     0, 0),
    FLD("tuya_did",     F_STR,  G_REBOOT, tuya_did,     0, 0),
    FLD("tuya_secret",  F_STR,  G_SECRET, tuya_secret,  0, 0),
    FLD("ntp_server",   F_STR,  G_REBOOT, ntp_server,   0, 0),

    FLD("bac_name",     F_STR,  G_REBOOT, bac_name,     1, 0),
    FLD("bac_auto",     F_BOOL, G_REBOOT, bac_auto,     0, 1),
    FLD("bac_instance", F_U32,  G_REBOOT, bac_instance, 0, 4194302),

    FLD("web_user",     F_STR,  G_LIVE,   web_user,     1, 0),
    FLD("web_pass",     F_STR,  G_SECRET, web_pass,     4, 0),

    DI_FIELDS(1),  DI_FIELDS(2),  DI_FIELDS(3),  DI_FIELDS(4),
    DI_FIELDS(5),  DI_FIELDS(6),  DI_FIELDS(7),  DI_FIELDS(8),
    DI_FIELDS(9),  DI_FIELDS(10), DI_FIELDS(11), DI_FIELDS(12),
    DI_FIELDS(13), DI_FIELDS(14), DI_FIELDS(15), DI_FIELDS(16),
    DO_FIELDS(1),  DO_FIELDS(2),  DO_FIELDS(3),  DO_FIELDS(4),
    DO_FIELDS(5),  DO_FIELDS(6),  DO_FIELDS(7),  DO_FIELDS(8),
    DO_FIELDS(9),  DO_FIELDS(10), DO_FIELDS(11), DO_FIELDS(12),
    DO_FIELDS(13), DO_FIELDS(14), DO_FIELDS(15), DO_FIELDS(16),
    AI_FIELDS(1),  AI_FIELDS(2),  AI_FIELDS(3),  AI_FIELDS(4),
};

const uint16_t settings_field_count = (uint16_t)(sizeof(settings_fields) / sizeof(settings_fields[0]));

_Static_assert(DI_COUNT == 16u && DO_COUNT == 16u && AI_COUNT == 4u, "update the DI/DO/AI field lines");

/* ---- storage --------------------------------------------------------------- */

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) */
static uint16_t crc16(const uint8_t *p, uint32_t len)
{
    uint16_t crc = 0xFFFF;

    while (len--)
    {
        crc ^= (uint16_t)(*p++ << 8);
        for (uint8_t b = 0; b < 8; b++)
        {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static uint16_t settings_crc(const settings_t *s)
{
    return crc16((const uint8_t *)s, offsetof(settings_t, crc));
}

static void copy_str(char *dst, const char *src, size_t size)
{
    strncpy(dst, src, size - 1u);
    dst[size - 1u] = '\0';
}

void settings_defaults(settings_t *s)
{
    static const uint8_t mac[6] = CFG_MAC_ADDR;
    static const uint8_t ip[4] = CFG_IP_ADDR, sn[4] = CFG_SUBNET_MASK, gw[4] = CFG_GATEWAY;
    static const uint8_t peer[4] = {192, 168, 1, 100};

    memset(s, 0, sizeof(*s));
    s->magic = SETTINGS_MAGIC;

    copy_str(s->dev_name, CFG_DEVICE_NAME, sizeof(s->dev_name));
    memcpy(s->mac, mac, 6);
    if ((mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) == 0)
    {
        (void)esp_read_mac(s->mac, ESP_MAC_ETH);    /* this board's own MAC */
    }
    memcpy(s->ip, ip, 4);
    memcpy(s->subnet, sn, 4);
    memcpy(s->gateway, gw, 4);

    s->http_en = 1;
    s->tcps_en = 1;
    s->tcps_port = 4196;
    memcpy(s->tcpc_ip, peer, 4);
    s->tcpc_port = 4196;
    s->udps_en = 1;
    s->udps_proto = PROTO_BACNET_IP;
    s->udps_port = 47808;
    memcpy(s->udpc_ip, peer, 4);
    s->udpc_port = 4197;

    memcpy(s->mqtt_ip, peer, 4);
    s->mqtt_port = 1883;
    copy_str(s->mqtt_client, "hs-nio-16", sizeof(s->mqtt_client));
    copy_str(s->mqtt_state, "hs-nio/state", sizeof(s->mqtt_state));
    copy_str(s->mqtt_cmd, "hs-nio/set", sizeof(s->mqtt_cmd));

    s->mbt_en = 1;
    s->mbt_port = 502;

    s->rs_proto = PROTO_MODBUS_RTU;
    s->rs_addr = 1;
    s->rs_baud = 9600;
    s->rs_stop = 1;

    s->tuya_region = 5;             /* India */
    copy_str(s->ntp_server, "pool.ntp.org", sizeof(s->ntp_server));

    copy_str(s->bac_name, CFG_DEVICE_NAME, sizeof(s->bac_name));
    s->bac_auto = 1;

    copy_str(s->web_user, CFG_WEB_USER, sizeof(s->web_user));
    copy_str(s->web_pass, CFG_WEB_PASSWORD, sizeof(s->web_pass));

    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        snprintf(s->di[i].name, NAME_LEN, "DI-%u", (unsigned)(i + 1u));
        s->di[i].target = (uint8_t)(i % DO_COUNT + 1u);
        s->di[i].report = 1;
        s->di[i].pulse_ms = 500;
    }
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        snprintf(s->dout[i].name, NAME_LEN, "DO-%u", (unsigned)(i + 1u));
    }
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        snprintf(s->ai[i].name, NAME_LEN, "AI-%u", (unsigned)(i + 1u));
        copy_str(s->ai[i].unit, "V", sizeof(s->ai[i].unit));
        s->ai[i].scale = 1510;      /* 0..5 V terminal through the A16 v3 divider */
    }
    s->crc = settings_crc(s);
}

bool settings_load(void)
{
    settings_t s;

    if (eeprom_read(SETTINGS_ADDR, &s, sizeof(s)) &&
        s.magic == SETTINGS_MAGIC && s.crc == settings_crc(&s))
    {
        g_settings = s;
        return true;
    }
    settings_defaults(&g_settings);
    return false;
}

bool settings_save(const settings_t *in)
{
    static settings_t back;     /* static: keeps ~0.5 KB off the stack */
    settings_t s = *in;

    s.magic = SETTINGS_MAGIC;
    s.crc   = settings_crc(&s);

    return eeprom_write(SETTINGS_ADDR, &s, sizeof(s)) &&
           eeprom_read(SETTINGS_ADDR, &back, sizeof(back)) &&
           memcmp(&s, &back, sizeof(s)) == 0;
}

uint32_t settings_bacnet_instance(void)
{
    const uint8_t *m = g_settings.mac;

    if (g_settings.bac_auto)
    {
        return (((uint32_t)m[3] << 16) | ((uint32_t)m[4] << 8) | m[5]) % 4194303u;
    }
    return g_settings.bac_instance;
}
