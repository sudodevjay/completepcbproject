/**
  ******************************************************************************
  * @file    tuya.c
  * @brief   Tuya cloud over TuyaLink. See tuya.h.
  *
  * Sources: Tuya "MQTT Standard Protocol" / "Thing model" / "RPC channel"
  * docs (developer.tuya.com), tuya/tuya-iot-core-sdk src/tuyalink_core.c,
  * KinCony hzkincony/esphome-tuya-iot.
  *
  * Reconnects are done here (esp-mqtt auto-reconnect is off): every login
  * needs a fresh timestamp in the username and password.
  ******************************************************************************
  */
#include "tuya.h"
#include "settings.h"
#include "io.h"
#include "w5500.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "esp_log.h"
#include "mqtt_client.h"
#include "esp_netif_sntp.h"
#include "psa/crypto.h"
#include "cJSON.h"
#include "qrcode.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define RETRY_MS          10000u
#define FULL_REPORT_MS    300000u     /* everything again every 5 min */
#define AI_REPORT_MS      10000u
#define QR_RETRY_MS       30000u
#define RX_MAX            1024u
#define TIME_VALID        1700000000  /* any clock before 2023 is not set yet */

static const char *TAG = "tuya";

/* Go Daddy Root Certificate Authority - G2 (tuya-iot-core-sdk tuya_cacert.h) */
static const char TUYA_CA[] =
"-----BEGIN CERTIFICATE-----\n"
"MIIDxTCCAq2gAwIBAgIBADANBgkqhkiG9w0BAQsFADCBgzELMAkGA1UEBhMCVVMx\n"
"EDAOBgNVBAgTB0FyaXpvbmExEzARBgNVBAcTClNjb3R0c2RhbGUxGjAYBgNVBAoT\n"
"EUdvRGFkZHkuY29tLCBJbmMuMTEwLwYDVQQDEyhHbyBEYWRkeSBSb290IENlcnRp\n"
"ZmljYXRlIEF1dGhvcml0eSAtIEcyMB4XDTA5MDkwMTAwMDAwMFoXDTM3MTIzMTIz\n"
"NTk1OVowgYMxCzAJBgNVBAYTAlVTMRAwDgYDVQQIEwdBcml6b25hMRMwEQYDVQQH\n"
"EwpTY290dHNkYWxlMRowGAYDVQQKExFHb0RhZGR5LmNvbSwgSW5jLjExMC8GA1UE\n"
"AxMoR28gRGFkZHkgUm9vdCBDZXJ0aWZpY2F0ZSBBdXRob3JpdHkgLSBHMjCCASIw\n"
"DQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAL9xYgjx+lk09xvJGKP3gElY6SKD\n"
"E6bFIEMBO4Tx5oVJnyfq9oQbTqC023CYxzIBsQU+B07u9PpPL1kwIuerGVZr4oAH\n"
"/PMWdYA5UXvl+TW2dE6pjYIT5LY/qQOD+qK+ihVqf94Lw7YZFAXK6sOoBJQ7Rnwy\n"
"DfMAZiLIjWltNowRGLfTshxgtDj6AozO091GB94KPutdfMh8+7ArU6SSYmlRJQVh\n"
"GkSBjCypQ5Yj36w6gZoOKcUcqeldHraenjAKOc7xiID7S13MMuyFYkMlNAJWJwGR\n"
"tDtwKj9useiciAF9n9T521NtYJ2/LOdYq7hfRvzOxBsDPAnrSTFcaUaz4EcCAwEA\n"
"AaNCMEAwDwYDVR0TAQH/BAUwAwEB/zAOBgNVHQ8BAf8EBAMCAQYwHQYDVR0OBBYE\n"
"FDqahQcQZyi27/a9BUFuIMGU2g/eMA0GCSqGSIb3DQEBCwUAA4IBAQCZ21151fmX\n"
"WWcDYfF+OwYxdS2hII5PZYe096acvNjpL9DbWu7PdIxztDhC2gV7+AJ1uP2lsdeu\n"
"9tfeE8tTEH6KRtGX+rcuKxGrkLAngPnon1rpN5+r5N9ss4UXnT3ZJE95kTXWXwTr\n"
"gIOrmgIttRD02JDHBHNA7XIloKmf7J6raBKZV8aPEjoJpL1E/QYVN8Gb5DKj7Tjo\n"
"2GTzLH4U/ALqn83/B2gX2yKQOC16jdFU8WnjXzPKej17CuPKf1855eJ1usV2GDPO\n"
"LPAvTK33sefOT6jEm0pUBsV/fdUID+Ic/n4XuKxe9tQWskMJDE32p2u0mYRlynqI\n"
"4uJEvlz36hz1\n"
"-----END CERTIFICATE-----\n";

static const char *const HOSTS[TUYA_REGION_MAX + 1u] =
{
    "m1.tuyacn.com",        /* China */
    "m1.tuyaus.com",        /* America West */
    "m1-ueaz.tuyaus.com",   /* America East */
    "m1.tuyaeu.com",        /* Europe Central */
    "m1-weaz.tuyaeu.com",   /* Europe West */
    "m1.tuyain.com",        /* India */
    "m1-sg.iotbing.com",    /* Singapore */
};

typedef enum { RX_SET = 0, RX_RPC } rx_kind_t;

typedef struct
{
    uint8_t kind;
    char    data[RX_MAX];
} rx_msg_t;

static bool                     s_on;
static bool                     s_sntp;
static esp_mqtt_client_handle_t s_cli;
static QueueHandle_t            s_q;
static volatile bool            s_conn;         /* written by the esp-mqtt task */
static volatile bool            s_conn_new;     /* just connected: full report, QR request */
static volatile int             s_last_err;     /* 0, or the CONNACK refusal code */
static uint32_t                 s_try_at;
static bool                     s_tried;
static uint32_t                 s_full_at, s_ai_at, s_qr_at;
static uint32_t                 s_msg_id;
static uint16_t                 s_ai_last[AI_COUNT];
static char                     s_bind[128];
static char                     s_qr_rpc_id[16];
static char                     s_topic[96];

/* ---- helpers -------------------------------------------------------------------- */

bool tuya_time_ok(void)
{
    return time(NULL) > TIME_VALID;
}

static bool hmac_hex(const char *key, const char *msg, char out[65])
{
    psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t k = 0;
    uint8_t d[32];
    size_t n = 0;
    psa_status_t st;

    if (psa_crypto_init() != PSA_SUCCESS)
    {
        return false;
    }
    psa_set_key_type(&at, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&at, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&at, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    if (psa_import_key(&at, (const uint8_t *)key, strlen(key), &k) != PSA_SUCCESS)
    {
        return false;
    }
    st = psa_mac_compute(k, PSA_ALG_HMAC(PSA_ALG_SHA_256), (const uint8_t *)msg, strlen(msg), d, sizeof(d), &n);
    (void)psa_destroy_key(k);
    if (st != PSA_SUCCESS || n != 32u)
    {
        return false;
    }
    for (uint8_t i = 0; i < 32; i++)
    {
        sprintf(out + 2 * i, "%02x", d[i]);
    }
    out[64] = 0;
    return true;
}

static const char *topic(const char *suffix)
{
    snprintf(s_topic, sizeof(s_topic), "tylink/%s/%s", g_settings.tuya_did, suffix);
    return s_topic;
}

static void publish(const char *suffix, const char *json, int len)
{
    if (s_cli && s_conn)
    {
        (void)esp_mqtt_client_publish(s_cli, topic(suffix), json, len, 1, 0);
    }
}

/* ---- esp-mqtt task ---------------------------------------------------------------- */

static void on_mqtt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t e = (esp_mqtt_event_handle_t)data;
    (void)arg; (void)base;

    switch ((esp_mqtt_event_id_t)id)
    {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "connected");
            s_last_err = 0;
            s_conn = true;
            s_conn_new = true;
            (void)esp_mqtt_client_subscribe(e->client, topic("channel/downlink/auto_subscribe"), 1);
            (void)esp_mqtt_client_subscribe(e->client, topic("thing/property/set"), 1);
            (void)esp_mqtt_client_subscribe(e->client, topic("channel/rpc/response"), 1);
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "disconnected");
            s_conn = false;
            break;

        case MQTT_EVENT_ERROR:
            if (e->error_handle && e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
            {
                s_last_err = e->error_handle->connect_return_code;
                ESP_LOGE(TAG, "login refused (%d): check Device ID / Secret / region", s_last_err);
            }
            else
            {
                s_last_err = -1;
            }
            break;

        case MQTT_EVENT_DATA:
        {
            /* one complete message (the buffer holds it whole), queued for the main loop */
            static rx_msg_t m;
            const char *t = e->topic;
            int tl = e->topic_len;

            if (e->current_data_offset != 0 || e->data_len != e->total_data_len || e->data_len >= (int)RX_MAX)
            {
                break;
            }
            if (tl > 18 && memcmp(t + tl - 18, "thing/property/set", 18) == 0)
            {
                m.kind = RX_SET;
            }
            else if (tl > 20 && memcmp(t + tl - 20, "channel/rpc/response", 20) == 0)
            {
                m.kind = RX_RPC;
            }
            else
            {
                break;
            }
            memcpy(m.data, e->data, (size_t)e->data_len);
            m.data[e->data_len] = '\0';
            (void)xQueueSend(s_q, &m, 0);
            break;
        }

        default:
            break;
    }
}

/* ---- connect ------------------------------------------------------------------------ */

static void connect_now(void)
{
    char user[TUYA_LEN + 80], pass[65], sign[TUYA_LEN + 80], cid[TUYA_LEN + 12], uri[64];
    long ts = (long)time(NULL);
    const char *did = g_settings.tuya_did;
    uint8_t r = (g_settings.tuya_region <= TUYA_REGION_MAX) ? g_settings.tuya_region : TUYA_REGION_IN;

    if (s_cli)
    {
        esp_mqtt_client_destroy(s_cli);
        s_cli = NULL;
    }
    s_conn = false;

    snprintf(user, sizeof(user), "%s|signMethod=hmacSha256,timestamp=%ld,secureMode=1,accessType=1", did, ts);
    snprintf(sign, sizeof(sign), "deviceId=%s,timestamp=%ld,secureMode=1,accessType=1", did, ts);
    snprintf(cid, sizeof(cid), "tuyalink_%s", did);
    snprintf(uri, sizeof(uri), "mqtts://%s:8883", HOSTS[r]);
    if (!hmac_hex(g_settings.tuya_secret, sign, pass))
    {
        ESP_LOGE(TAG, "HMAC failed");
        return;
    }

    esp_mqtt_client_config_t c =
    {
        .broker.address.uri = uri,
        .broker.verification.certificate = TUYA_CA,
        /* as KinCony: their hosts are not checked against the certificate name */
        .broker.verification.skip_cert_common_name_check = true,
        .credentials.client_id = cid,
        .credentials.username = user,
        .credentials.authentication.password = pass,
        .session.keepalive = 60,
        .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,
        .network.disable_auto_reconnect = true,
        .network.timeout_ms = 10000,
        .buffer.size = 2048,
    };

    s_cli = esp_mqtt_client_init(&c);      /* copies the strings */
    memset(pass, 0, sizeof(pass));
    if (s_cli == NULL)
    {
        return;
    }
    (void)esp_mqtt_client_register_event(s_cli, ESP_EVENT_ANY_ID, on_mqtt, NULL);
    ESP_LOGI(TAG, "connecting to %s as %s", HOSTS[r], did);
    (void)esp_mqtt_client_start(s_cli);
}

/* ---- reports ------------------------------------------------------------------------- */

typedef struct
{
    char *buf;
    int   len, size;
    bool  first;
    long  t;
} rep_t;

static void rep_begin(rep_t *r, char *buf, int size)
{
    r->buf = buf;
    r->size = size;
    r->t = (long)time(NULL);
    r->first = true;
    r->len = snprintf(buf, (size_t)size, "{\"msgId\":\"%lu\",\"time\":%ld,\"data\":{",
                      (unsigned long)++s_msg_id, r->t);
}

static void rep_add(rep_t *r, const char *code, unsigned n, const char *val)
{
    if (r->len < r->size)
    {
        r->len += snprintf(r->buf + r->len, (size_t)(r->size - r->len), "%s\"%s_%u\":{\"value\":%s,\"time\":%ld}",
                           r->first ? "" : ",", code, n, val, r->t);
        r->first = false;
    }
}

static void rep_send(rep_t *r)
{
    if (!r->first && r->len + 3 < r->size)
    {
        r->len += snprintf(r->buf + r->len, (size_t)(r->size - r->len), "}}");
        publish("thing/property/report", r->buf, r->len);
    }
}

static void add_ai(rep_t *r, uint8_t i)
{
    char v[12];

    /* milli-units -> hundredths (scale 2 on the platform) */
    snprintf(v, sizeof(v), "%lu", (unsigned long)(io_ai_val(i) / 10u));
    rep_add(r, "analog", i + 1u, v);
    s_ai_last[i] = (uint16_t)(io_ai_val(i) / 10u);
}

static void report_all(void)
{
    static char buf[2048];
    rep_t r;

    rep_begin(&r, buf, sizeof(buf));
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        rep_add(&r, "switch", i + 1u, io_do(i) ? "true" : "false");
    }
    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        rep_add(&r, "input", i + 1u, io_di(i) ? "true" : "false");
    }
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        add_ai(&r, i);
    }
    rep_send(&r);
    s_full_at = s_ai_at = millis();
}

void tuya_events(uint32_t ev)
{
    static char buf[1536];
    rep_t r;

    if (!s_on || !s_conn)
    {
        return;
    }
    rep_begin(&r, buf, sizeof(buf));
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        if (ev & EV_DO(i))
        {
            rep_add(&r, "switch", i + 1u, io_do(i) ? "true" : "false");
        }
    }
    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        if (ev & EV_DI(i))
        {
            rep_add(&r, "input", i + 1u, io_di(i) ? "true" : "false");
        }
    }
    rep_send(&r);
}

static void report_ai(void)
{
    char buf[512];
    rep_t r;

    rep_begin(&r, buf, sizeof(buf));
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        uint16_t v = (uint16_t)(io_ai_val(i) / 10u);
        uint16_t d = (v > s_ai_last[i]) ? (uint16_t)(v - s_ai_last[i]) : (uint16_t)(s_ai_last[i] - v);
        if (d >= 2u)        /* changed by 0.02 or more */
        {
            add_ai(&r, i);
        }
    }
    rep_send(&r);
}

/* ---- received ------------------------------------------------------------------------- */

static void on_set(const char *json)
{
    cJSON *root = cJSON_Parse(json), *data, *it, *id;
    char ans[96];
    int code = 0, n;

    if (root == NULL)
    {
        return;
    }
    id = cJSON_GetObjectItem(root, "msgId");
    data = cJSON_GetObjectItem(root, "data");
    cJSON_ArrayForEach(it, data)
    {
        unsigned ch;
        if (it->string && sscanf(it->string, "switch_%u", &ch) == 1 && ch >= 1u && ch <= DO_COUNT && cJSON_IsBool(it))
        {
            io_do_set((uint8_t)(ch - 1u), cJSON_IsTrue(it));   /* the change event reports it back */
        }
        else
        {
            code = 2003;        /* property not defined / not writable */
        }
    }
    n = snprintf(ans, sizeof(ans), "{\"msgId\":\"%s\",\"time\":%ld,\"code\":%d}",
                 cJSON_IsString(id) ? id->valuestring : "", (long)time(NULL), code);
    publish("thing/property/set_response", ans, n);
    cJSON_Delete(root);
}

static void on_rpc(const char *json)
{
    cJSON *root = cJSON_Parse(json), *id, *url;

    if (root == NULL)
    {
        return;
    }
    id = cJSON_GetObjectItem(root, "msgId");
    url = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(root, "data"), "result"), "shortUrl");
    if (cJSON_IsString(id) && strcmp(id->valuestring, s_qr_rpc_id) == 0 && cJSON_IsString(url))
    {
        strncpy(s_bind, url->valuestring, sizeof(s_bind) - 1u);
        s_bind[sizeof(s_bind) - 1u] = '\0';
        ESP_LOGI(TAG, "binding link: %s", s_bind);
    }
    cJSON_Delete(root);
}

static void request_qr(void)
{
    char buf[200];
    int n;

    snprintf(s_qr_rpc_id, sizeof(s_qr_rpc_id), "%lu", (unsigned long)++s_msg_id);
    n = snprintf(buf, sizeof(buf),
                 "{\"msgId\":\"%s\",\"time\":%ld,\"data\":{\"api\":\"tuya.device.qrcode.bind.info.get\",\"apiVersion\":\"1.0\",\"params\":{}}}",
                 s_qr_rpc_id, (long)time(NULL));
    publish("channel/rpc/request", buf, n);
    s_qr_at = millis();
}

/* ---- public ----------------------------------------------------------------------------- */

void tuya_init(void)
{
    char out[65];
    s_on = g_settings.tuya_en && g_settings.tuya_did[0] && g_settings.tuya_secret[0];
    if (!s_on)
    {
        return;
    }
    s_q = xQueueCreate(4, sizeof(rx_msg_t));
    /* known-answer check of the HMAC, example from the Tuya MQTT protocol doc */
    if (hmac_hex("ffad8eb66ae8c717",
                 "deviceId=6c828cba434ff40c074wF2,timestamp=1607635284,secureMode=1,accessType=1", out) &&
        strcmp(out, "9088f1608df4744e2a933ff905ffdde58dc7213510f25ad786a89896a5ea1104") != 0)
    {
        ESP_LOGE(TAG, "HMAC self-test failed");
    }
}

void tuya_link_up(void)
{
    if (!s_on || s_sntp)
    {
        return;
    }
    esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG(g_settings.ntp_server[0] ? g_settings.ntp_server : "pool.ntp.org");
    if (esp_netif_sntp_init(&c) == ESP_OK)
    {
        s_sntp = true;
    }
}

void tuya_poll(void)
{
    static rx_msg_t m;
    uint32_t now = millis();

    if (!s_on)
    {
        return;
    }

    while (xQueueReceive(s_q, &m, 0) == pdTRUE)
    {
        if (m.kind == RX_SET)
        {
            on_set(m.data);
        }
        else
        {
            on_rpc(m.data);
        }
    }

    if (!s_conn)
    {
        if (w5500_link_up() && tuya_time_ok() && (!s_tried || (now - s_try_at) >= RETRY_MS))
        {
            s_tried = true;
            s_try_at = now;
            connect_now();
        }
        return;
    }

    if (s_conn_new)
    {
        s_conn_new = false;
        report_all();
        if (s_bind[0] == '\0')
        {
            request_qr();
        }
    }
    if ((now - s_full_at) >= FULL_REPORT_MS)
    {
        report_all();
    }
    else if ((now - s_ai_at) >= AI_REPORT_MS)
    {
        s_ai_at = now;
        report_ai();
    }
    if (s_bind[0] == '\0' && (now - s_qr_at) >= QR_RETRY_MS)
    {
        request_qr();
    }
}

const char *tuya_state(void)
{
    if (!g_settings.tuya_en)
    {
        return "off";
    }
    if (!s_on)
    {
        return "licence missing";
    }
    if (!tuya_time_ok())
    {
        return "waiting for time (NTP)";
    }
    if (s_conn)
    {
        return "connected";
    }
    if (s_last_err > 0)
    {
        return "login refused";
    }
    return "connecting";
}

const char *tuya_bind_url(void)
{
    return s_bind;
}

/* ---- QR code as SVG ---------------------------------------------------------------- */

static sb_t *s_svg;

static void svg_draw(esp_qrcode_handle_t q)
{
    int n = esp_qrcode_get_size(q);
    char t[160];

    snprintf(t, sizeof(t), "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"-4 -4 %d %d\" width=\"240\" height=\"240\">", n + 8, n + 8);
    sb_str(s_svg, t);
    snprintf(t, sizeof(t), "<rect x=\"-4\" y=\"-4\" width=\"%d\" height=\"%d\" fill=\"#fff\"/>", n + 8, n + 8);
    sb_str(s_svg, t);
    sb_str(s_svg, "<path fill=\"#000\" d=\"");
    for (int y = 0; y < n; y++)
    {
        for (int x = 0; x < n; )
        {
            int run = 0;
            while (x + run < n && esp_qrcode_get_module(q, x + run, y))
            {
                run++;
            }
            if (run)
            {
                snprintf(t, sizeof(t), "M%d %dh%dv1h-%dz", x, y, run, run);
                sb_str(s_svg, t);
                x += run;
            }
            else
            {
                x++;
            }
        }
    }
    sb_str(s_svg, "\"/></svg>");
}

bool tuya_bind_svg(sb_t *out)
{
    esp_qrcode_config_t c = ESP_QRCODE_CONFIG_DEFAULT();

    if (s_bind[0] == '\0')
    {
        return false;
    }
    c.display_func = svg_draw;
    c.max_qrcode_version = 10;
    s_svg = out;
    return esp_qrcode_generate(&c, s_bind) == ESP_OK;
}
