/**
  ******************************************************************************
  * @file    settings.h
  * @brief   All settings, kept in NVS flash (eeprom.c) with a magic word and CRC.
  *          Blank or corrupt storage falls back to the defaults.
  *
  * The web page reads and writes settings by name through a field table
  * (settings_fields[]), so a new setting only needs a struct member and one
  * table line.
  ******************************************************************************
  */
#ifndef __SETTINGS_H
#define __SETTINGS_H

#include "main.h"

/* protocol choices */
#define PROTO_STRING        0u      /* ASCII commands, see cmd.c */
#define PROTO_BACNET_IP     1u      /* UDP server only */
#define PROTO_MODBUS_RTU    1u      /* RS485 only */

/* input actions */
#define DI_ACT_NONE         0u
#define DI_ACT_FOLLOW       1u      /* output = input */
#define DI_ACT_TOGGLE       2u      /* toggle output on each activation */
#define DI_ACT_PULSE        3u      /* output on for pulse_ms on each activation */
#define DI_ACT_ON           4u      /* activation switches output on */
#define DI_ACT_OFF          5u      /* activation switches output off */
#define DI_ACT_TOGGLE_ANY   6u      /* toggle output on every change (normal on/off wall switch) */
#define DI_ACT_MAX          6u

/* output power-on states */
#define DO_PWR_OFF          0u
#define DO_PWR_ON           1u
#define DO_PWR_LAST         2u      /* the state before the power went off (io.c, NVS) */

#define NAME_LEN            16u
#define TOPIC_LEN           48u
#define CRED_LEN            24u
#define TUYA_LEN            40u

typedef struct
{
    char     name[NAME_LEN];
    uint8_t  invert;
    uint8_t  action;
    uint8_t  target;            /* output 1..DO_COUNT */
    uint8_t  report;            /* send DIn=x on change */
    uint16_t pulse_ms;
} di_cfg_t;

typedef struct
{
    char     name[NAME_LEN];
    uint8_t  power_on;          /* state after power-up: DO_PWR_xxx */
    uint8_t  reserved;
} do_cfg_t;

/* analog input: value = millivolts at the pin * scale / 1000, in milli-units
 * (mV for "V", uA for "mA"). KC868-A16 v3: 0..5 V terminal -> scale 1510 */
typedef struct
{
    char     name[NAME_LEN];
    char     unit[8];
    uint16_t scale;             /* x 0.001 */
} ai_cfg_t;

typedef struct
{
    uint32_t magic;

    /* ---- network (reboot) */
    char     dev_name[24];
    uint8_t  mac[6];
    uint8_t  ip[4];
    uint8_t  subnet[4];
    uint8_t  gateway[4];
    uint8_t  dhcp_en;           /* address from DHCP; the static one is the fallback setting */

    /* ---- protocols (reboot) */
    uint8_t  http_en;           /* URL command API /cmd */
    char     http_secret[CRED_LEN];

    uint8_t  tcps_en, tcps_proto;
    uint16_t tcps_port;

    uint8_t  tcpc_en, tcpc_proto;
    uint8_t  tcpc_ip[4];
    uint16_t tcpc_port;

    uint8_t  udps_en, udps_proto;
    uint16_t udps_port;

    uint8_t  udpc_en, udpc_proto;
    uint8_t  udpc_ip[4];
    uint16_t udpc_port;

    uint8_t  mqtt_en;
    uint8_t  mqtt_ip[4];
    uint16_t mqtt_port;
    char     mqtt_user[CRED_LEN];
    char     mqtt_pass[CRED_LEN];
    char     mqtt_client[CRED_LEN];
    char     mqtt_state[TOPIC_LEN];
    char     mqtt_cmd[TOPIC_LEN];

    uint8_t  mbt_en;
    uint16_t mbt_port;

    uint8_t  rs_en, rs_proto, rs_addr, rs_stop, rs_parity;
    uint32_t rs_baud;

    uint8_t  tuya_en;           /* Tuya cloud (Smart Life app), tuya.c */
    uint8_t  tuya_region;       /* TUYA_REGION_xxx in tuya.h */
    char     tuya_pid[TUYA_LEN];    /* product ID from the Tuya licence */
    char     tuya_did[TUYA_LEN];    /* device ID */
    char     tuya_secret[TUYA_LEN]; /* device secret */
    char     ntp_server[TOPIC_LEN]; /* time for TLS / Tuya */

    char     bac_name[32];
    uint8_t  bac_auto;          /* instance from the MAC */
    uint32_t bac_instance;

    /* ---- system (live) */
    char     web_user[CRED_LEN];
    char     web_pass[CRED_LEN];

    /* ---- I/O (live) */
    di_cfg_t di[DI_COUNT];
    do_cfg_t dout[DO_COUNT];
    ai_cfg_t ai[AI_COUNT];

    uint16_t crc;
} settings_t;

/* field table, for the web page */
typedef enum
{
    F_U8 = 0, F_U16, F_U32, F_BOOL, F_IP, F_MAC, F_STR
} ftype_t;

#define G_LIVE     0u       /* applied at once */
#define G_REBOOT   1u       /* needs a restart */
#define G_SECRET   2u       /* live, never sent back to the page */

typedef struct
{
    const char *key;
    uint8_t     type;
    uint8_t     group;
    uint16_t    off;
    uint16_t    size;
    uint32_t    min, max;
} field_t;

extern const field_t  settings_fields[];
extern const uint16_t settings_field_count;

extern settings_t g_settings;

bool settings_load(void);                   /* true if the EEPROM held valid settings */
bool settings_save(const settings_t *s);    /* writes and reads back */
void settings_defaults(settings_t *s);

/* BACnet device instance in use (auto from MAC or the stored one) */
uint32_t settings_bacnet_instance(void);

#endif /* __SETTINGS_H */
