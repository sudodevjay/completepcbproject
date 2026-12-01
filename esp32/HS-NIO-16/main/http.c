/**
  ******************************************************************************
  * @file    http.c
  * @brief   Web server. See http.h.
  *
  * A request is parsed as it arrives, byte by byte:
  *   request line ("POST /api/config HTTP/1.1") -> kept
  *   header lines -> Content-Length and Authorization are kept
  *   empty line, then Content-Length bytes      -> the body, kept
  * Every answer closes the connection.
  ******************************************************************************
  */
#include "http.h"
#include "net.h"
#include "w5500.h"
#include "settings.h"
#include "eeprom.h"
#include "io.h"
#include "cmd.h"
#include "util.h"
#include "mqtt.h"
#include "bacnet.h"
#include "webpage.h"
#include "tuya.h"
#include <time.h>
#include <string.h>

#define LINE_MAX_HTTP 200u
#define HDR_MAX       128u
#define BODY_MAX      6144u     /* the Inputs page posts 16 x 6 fields */
#define OUT_MAX       8192u
#define REBOOT_DELAY  1500u     /* ms after the answer, so it gets out first */

typedef enum
{
    RQ_LINE = 0,
    RQ_HEADER,
    RQ_BODY,
    RQ_DONE
} rq_state_t;

typedef struct
{
    rq_state_t st;
    char       line[LINE_MAX_HTTP];
    uint16_t   line_len;
    char       hdr[HDR_MAX];
    uint8_t    hdr_len;
    char       auth[64];        /* base64 of "user:password" */
    char       body[BODY_MAX];
    uint16_t   body_len;
    uint16_t   body_rx;
    uint16_t   content_len;
} request_t;

static request_t s_req[2];
static char      s_out[OUT_MAX];
static bool      s_reboot;
static uint32_t  s_reboot_at;

/* ---- sending ---------------------------------------------------------------------- */

static void send_head(uint8_t sock, const char *status, const char *type, uint32_t len, bool login)
{
    char h[256];
    sb_t sb;

    sb_init(&sb, h, sizeof(h));
    sb_str(&sb, "HTTP/1.1 ");
    sb_str(&sb, status);
    sb_str(&sb, "\r\nContent-Type: ");
    sb_str(&sb, type);
    sb_str(&sb, "\r\nContent-Length: ");
    sb_u32(&sb, len);
    if (login)
    {
        sb_str(&sb, "\r\nWWW-Authenticate: Basic realm=\"IO Controller\"");
    }
    sb_str(&sb, "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n");
    (void)w5500_send(sock, (const uint8_t *)h, sb.len);
}

static void send_text(uint8_t sock, const char *status, const char *type, const char *body, uint32_t len)
{
    send_head(sock, status, type, len, false);
    (void)w5500_send(sock, (const uint8_t *)body, len);
}

static void send_json(uint8_t sock, sb_t *sb)
{
    send_text(sock, "200 OK", "application/json", sb->buf, sb->len);
}

/* ---- login -------------------------------------------------------------------- */

static int8_t b64(char c)
{
    if (c >= 'A' && c <= 'Z') return (int8_t)(c - 'A');
    if (c >= 'a' && c <= 'z') return (int8_t)(c - 'a' + 26);
    if (c >= '0' && c <= '9') return (int8_t)(c - '0' + 52);
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool b64_decode(const char *in, char *out, uint16_t max)
{
    uint32_t acc = 0;
    uint8_t bits = 0;
    uint16_t n = 0;

    for (; *in && *in != '='; in++)
    {
        int8_t v = b64(*in);
        if (v < 0)
        {
            return false;
        }
        acc = (acc << 6) | (uint32_t)v;
        bits = (uint8_t)(bits + 6u);
        if (bits >= 8)
        {
            bits = (uint8_t)(bits - 8u);
            if (n + 1u >= max)
            {
                return false;
            }
            out[n++] = (char)((acc >> bits) & 0xFF);
        }
    }
    out[n] = '\0';
    return true;
}

static bool authorized(const request_t *r)
{
    char up[56], *colon;
    bool ok;

    if (!b64_decode(r->auth, up, sizeof(up)) || (colon = strchr(up, ':')) == NULL)
    {
        return false;
    }
    *colon = '\0';
    /* both compared every time (no early exit), so timing tells nothing */
    ok = ((int)str_eq_ct(up, g_settings.web_user) & (int)str_eq_ct(colon + 1, g_settings.web_pass)) != 0;
    memset(up, 0, sizeof(up));
    return ok;
}

/* ---- JSON pages ----------------------------------------------------------------- */

static void kv_str(sb_t *sb, const char *k, const char *v, bool comma)
{
    if (comma)
    {
        sb_chr(sb, ',');
    }
    sb_json_str(sb, k);
    sb_chr(sb, ':');
    sb_json_str(sb, v);
}

static void kv_u32(sb_t *sb, const char *k, uint32_t v)
{
    sb_chr(sb, ',');
    sb_json_str(sb, k);
    sb_chr(sb, ':');
    sb_u32(sb, v);
}

static void kv_ip(sb_t *sb, const char *k, const uint8_t ip[4])
{
    char t[16];
    sb_t s2;

    sb_init(&s2, t, sizeof(t));
    sb_ip(&s2, ip);
    kv_str(sb, k, t, true);
}

static void api_info(uint8_t sock)
{
    const settings_t *c = &g_settings;
    char t[20];
    sb_t sb, s2;

    sb_init(&sb, s_out, sizeof(s_out));
    sb_chr(&sb, '{');
    kv_str(&sb, "model", BOARD_MODEL, false);
    kv_str(&sb, "fw", FW_VERSION, true);
    kv_str(&sb, "build", __DATE__ " " __TIME__, true);
    sb_init(&s2, t, sizeof(t));
    sb_mac(&s2, c->mac, 0);
    kv_str(&sb, "serial", t, true);
    kv_str(&sb, "name", c->dev_name, true);
    kv_u32(&sb, "uptime", millis() / 1000u);
    {
        uint8_t ip[4], sn[4], gw[4];
        w5500_current_ip(ip, sn, gw);       /* from DHCP or the static setup */
        kv_ip(&sb, "ip", ip);
        kv_ip(&sb, "subnet", sn);
        kv_ip(&sb, "gateway", gw);
    }
    kv_u32(&sb, "dhcp", c->dhcp_en);
    sb_init(&s2, t, sizeof(t));
    sb_mac(&s2, c->mac, ':');
    kv_str(&sb, "mac", t, true);
    kv_u32(&sb, "link", w5500_link_up() ? 1u : 0u);
    kv_str(&sb, "eeprom", eeprom_name(), true);
    kv_str(&sb, "io", io_ok() ? "ok" : "expander error", true);
    kv_u32(&sb, "di_n", DI_COUNT);
    kv_u32(&sb, "do_n", DO_COUNT);
    kv_u32(&sb, "ai_n", AI_COUNT);
    kv_u32(&sb, "ao_n", AO_COUNT);
    kv_u32(&sb, "bac_instance", settings_bacnet_instance());
    kv_u32(&sb, "time", tuya_time_ok() ? (uint32_t)time(NULL) : 0u);
    kv_str(&sb, "tuya", tuya_state(), true);
    kv_str(&sb, "tuya_bind", tuya_bind_url(), true);

    sb_str(&sb, ",\"proto\":{");
    kv_str(&sb, "TCP Server", net_state(SOCK_TCPS), false);
    kv_str(&sb, "TCP Client", net_state(SOCK_TCPC), true);
    kv_str(&sb, (c->udps_proto == PROTO_BACNET_IP) ? "UDP Server (BACnet/IP)" : "UDP Server",
           net_state(SOCK_UDPS), true);
    kv_str(&sb, "UDP Client", net_state(SOCK_UDPC), true);
    kv_str(&sb, "MQTT", net_state(SOCK_MQTT), true);
    kv_str(&sb, "Modbus TCP", net_state(SOCK_MODBUS), true);
    kv_str(&sb, "HTTP Server (URL)", c->http_en ? "on" : "off", true);
    kv_str(&sb, "Tuya (Smart Life)", tuya_state(), true);
    kv_str(&sb, "RS485", !c->rs_en ? "off" : (c->rs_proto == PROTO_MODBUS_RTU ? "Modbus-RTU" : "String"), true);
    sb_str(&sb, "}}");
    send_json(sock, &sb);
}

static void arr(sb_t *sb, const char *k, uint8_t n, uint32_t (*get)(uint8_t))
{
    sb_chr(sb, ',');
    sb_json_str(sb, k);
    sb_str(sb, ":[");
    for (uint8_t i = 0; i < n; i++)
    {
        if (i)
        {
            sb_chr(sb, ',');
        }
        sb_u32(sb, get(i));
    }
    sb_chr(sb, ']');
}

static uint32_t g_di(uint8_t n)   { return io_di(n); }
static uint32_t g_do(uint8_t n)   { return io_do(n); }
static uint32_t g_ai(uint8_t n)   { return io_ai(n); }
static uint32_t g_aimv(uint8_t n) { return io_ai_mv(n); }
static uint32_t g_aiv(uint8_t n)  { return io_ai_val(n); }
static uint32_t g_ao(uint8_t n)   { return io_ao(n); }

static void api_io(uint8_t sock)
{
    sb_t sb;

    sb_init(&sb, s_out, sizeof(s_out));
    sb_str(&sb, "{\"t\":");
    sb_u32(&sb, millis());
    arr(&sb, "di", DI_COUNT, g_di);
    arr(&sb, "do", DO_COUNT, g_do);
    arr(&sb, "ai", AI_COUNT, g_ai);
    arr(&sb, "aimv", AI_COUNT, g_aimv);
    arr(&sb, "aiv", AI_COUNT, g_aiv);
    arr(&sb, "ao", AO_COUNT, g_ao);
    sb_chr(&sb, '}');
    send_json(sock, &sb);
}

static void api_config_get(uint8_t sock)
{
    const uint8_t *base = (const uint8_t *)&g_settings;
    sb_t sb;
    bool first = true;

    sb_init(&sb, s_out, sizeof(s_out));
    sb_chr(&sb, '{');
    for (uint16_t i = 0; i < settings_field_count; i++)
    {
        const field_t *f = &settings_fields[i];
        const uint8_t *p = base + f->off;

        if (f->group == G_SECRET)
        {
            continue;
        }
        if (!first)
        {
            sb_chr(&sb, ',');
        }
        first = false;
        sb_json_str(&sb, f->key);
        sb_chr(&sb, ':');
        switch (f->type)
        {
            case F_U8:
            case F_BOOL: sb_u32(&sb, *p); break;
            case F_U16:  { uint16_t v; memcpy(&v, p, 2); sb_u32(&sb, v); } break;
            case F_U32:  { uint32_t v; memcpy(&v, p, 4); sb_u32(&sb, v); } break;
            case F_IP:   { char t[16]; sb_t s2; sb_init(&s2, t, sizeof(t)); sb_ip(&s2, p); sb_json_str(&sb, t); } break;
            case F_MAC:  { char t[18]; sb_t s2; sb_init(&s2, t, sizeof(t)); sb_mac(&s2, p, ':'); sb_json_str(&sb, t); } break;
            case F_STR:  sb_json_str(&sb, (const char *)p); break;
            default:     sb_str(&sb, "null"); break;
        }
    }
    sb_chr(&sb, '}');
    send_json(sock, &sb);
}

/* ---- saving settings ----------------------------------------------------------- */

typedef struct
{
    settings_t  s;
    const char *err;
    const char *err_key;
    bool        reboot;
    bool        any;
} edit_t;

static edit_t s_edit;   /* static: settings_t is ~0.5 KB */

static bool mask_ok(const uint8_t m[4])
{
    uint32_t v = ((uint32_t)m[0] << 24) | ((uint32_t)m[1] << 16) | ((uint32_t)m[2] << 8) | m[3];
    uint32_t inv = ~v;

    return v != 0 && (inv & (inv + 1u)) == 0;
}

static void edit_field(const char *key, const char *val, void *ctx)
{
    edit_t *e = (edit_t *)ctx;
    const field_t *f = NULL;
    uint8_t *p, before[48];
    uint32_t v;

    if (e->err)
    {
        return;
    }
    for (uint16_t i = 0; i < settings_field_count; i++)
    {
        if (strcmp(settings_fields[i].key, key) == 0)
        {
            f = &settings_fields[i];
            break;
        }
    }
    if (f == NULL)
    {
        return;     /* unknown names are ignored */
    }
    if (f->group == G_SECRET && val[0] == '\0')
    {
        return;     /* empty password box = keep the old one */
    }

    p = (uint8_t *)&e->s + f->off;
    memcpy(before, p, f->size);

    switch (f->type)
    {
        case F_BOOL:
            *p = (val[0] == '1' || val[0] == 't' || val[0] == 'o') ? 1u : 0u;
            break;

        case F_U8:
        case F_U16:
        case F_U32:
            if (!parse_u32(val, f->max, &v) || v < f->min)
            {
                e->err = "value out of range";
                break;
            }
            if (f->type == F_U8)       { *p = (uint8_t)v; }
            else if (f->type == F_U16) { uint16_t w = (uint16_t)v; memcpy(p, &w, 2); }
            else                       { memcpy(p, &v, 4); }
            break;

        case F_IP:
            if (!parse_ip(val, p))
            {
                e->err = "invalid IP address";
            }
            break;

        case F_MAC:
            if (!parse_mac(val, p) || (p[0] & 1u))
            {
                e->err = "invalid MAC address (format 00:08:DC:11:22:33, first byte even)";
            }
            break;

        case F_STR:
            if (strlen(val) >= f->size)
            {
                e->err = "text too long";
            }
            else if (strlen(val) < f->min)
            {
                e->err = (f->min > 1u) ? "text too short" : "must not be empty";
            }
            else if (strchr(val, '"') || strchr(val, '\\'))
            {
                e->err = "quotes and backslashes are not allowed";
            }
            else
            {
                memset(p, 0, f->size);
                memcpy(p, val, strlen(val));
            }
            break;

        default:
            break;
    }

    if (e->err)
    {
        e->err_key = f->key;
        return;
    }
    e->any = true;
    /* a new MQTT password / Tuya secret also needs the restart that connects with it */
    if ((f->group == G_REBOOT || (f->group == G_SECRET && strncmp(f->key, "web_", 4) != 0)) &&
        memcmp(before, p, f->size) != 0)
    {
        e->reboot = true;
    }
}

/* checks that need several fields */
static const char *edit_check(const settings_t *s)
{
    if (s->ip[0] == 0 || s->ip[0] == 127 || s->ip[0] >= 224 || s->ip[3] == 0 || s->ip[3] == 255)
    {
        return "ip: not a host address";
    }
    if (!mask_ok(s->subnet))
    {
        return "subnet: invalid netmask";
    }
    if (s->tcps_en && s->tcps_port == CFG_HTTP_PORT)
    {
        return "tcps_port: port 80 is the web page";
    }
    if (s->mbt_en && s->mbt_port == CFG_HTTP_PORT)
    {
        return "mbt_port: port 80 is the web page";
    }
    if (s->tcps_en && s->mbt_en && s->tcps_port == s->mbt_port)
    {
        return "tcps_port: same port as Modbus TCP";
    }
    if (s->udps_en && s->udpc_en && s->udps_port == 40002u)
    {
        return "udps_port: 40002 is used by the UDP client";
    }
    return NULL;
}

static void api_config_post(uint8_t sock, const char *body)
{
    char msg[96];
    const char *err;
    sb_t sb;

    memset(&s_edit, 0, sizeof(s_edit));
    s_edit.s = g_settings;
    form_each(body, edit_field, &s_edit);

    sb_init(&sb, s_out, sizeof(s_out));
    if (s_edit.err)
    {
        sb_init(&sb, msg, sizeof(msg));
        sb_str(&sb, s_edit.err_key);
        sb_str(&sb, ": ");
        sb_str(&sb, s_edit.err);
        err = msg;
    }
    else
    {
        err = edit_check(&s_edit.s);
    }
    if (err == NULL && !settings_save(&s_edit.s))
    {
        err = "EEPROM write failed - not saved";
    }

    sb_init(&sb, s_out, sizeof(s_out));
    if (err)
    {
        sb_str(&sb, "{\"ok\":false,\"err\":");
        sb_json_str(&sb, err);
        sb_chr(&sb, '}');
        send_json(sock, &sb);
        return;
    }

    if (s_edit.reboot)
    {
        s_reboot = true;            /* network / protocol: restart with the new setup */
        s_reboot_at = millis();
    }
    else
    {
        g_settings = s_edit.s;      /* I/O names, actions, login: live */
    }
    sb_str(&sb, s_edit.reboot ? "{\"ok\":true,\"reboot\":true}" : "{\"ok\":true,\"reboot\":false}");
    send_json(sock, &sb);
}

/* ---- control ------------------------------------------------------------------- */

static void ok_json(uint8_t sock)
{
    static const char ok[] = "{\"ok\":true}";
    send_text(sock, "200 OK", "application/json", ok, sizeof(ok) - 1u);
}

static void api_do(uint8_t sock, const char *body)
{
    char n[4], v[4];
    uint32_t ch;

    if (!form_get(body, "n", n, sizeof(n)) || !form_get(body, "v", v, sizeof(v)) ||
        !parse_u32(n, DO_COUNT, &ch))
    {
        send_text(sock, "400 Bad Request", "text/plain", "bad request", 11);
        return;
    }
    if (ch == 0)
    {
        io_do_all(v[0] == '1');
    }
    else if (v[0] == 't')
    {
        io_do_toggle((uint8_t)(ch - 1u));
    }
    else
    {
        io_do_set((uint8_t)(ch - 1u), v[0] == '1');
    }
    api_io(sock);
}

static void api_ao(uint8_t sock, const char *body)
{
    char n[4], v[8];
    uint32_t ch, val;

    if (!form_get(body, "n", n, sizeof(n)) || !form_get(body, "v", v, sizeof(v)) ||
        !parse_u32(n, AO_COUNT, &ch) || ch == 0 || !parse_u32(v, AO_MAX, &val))
    {
        send_text(sock, "400 Bad Request", "text/plain", "bad request", 11);
        return;
    }
    io_ao_set((uint8_t)(ch - 1u), (uint16_t)val);
    api_io(sock);
}

/* GET /cmd?s=secret&c=DO1=1 */
static void url_cmd(uint8_t sock, const char *query)
{
    char secret[CRED_LEN], c[64], ans[128];
    sb_t sb;

    if (!g_settings.http_en)
    {
        send_text(sock, "404 Not Found", "text/plain", "HTTP Server is off", 18);
        return;
    }
    if (!form_get(query, "s", secret, sizeof(secret)))
    {
        secret[0] = '\0';
    }
    if (!str_eq_ct(secret, g_settings.http_secret))
    {
        send_text(sock, "403 Forbidden", "text/plain", "wrong secret", 12);
        return;
    }
    if (!form_get(query, "c", c, sizeof(c)))
    {
        c[0] = '\0';
    }
    sb_init(&sb, ans, sizeof(ans));
    cmd_exec(c, &sb);
    send_text(sock, "200 OK", "text/plain", ans, sb.len);
}

/* ---- routing ------------------------------------------------------------------- */

static void handle(uint8_t sock, request_t *r)
{
    char *path, *query = NULL, *end;
    bool post;

    r->body[r->body_len] = '\0';

    if (strncmp(r->line, "GET ", 4) == 0)
    {
        post = false;
        path = r->line + 4;
    }
    else if (strncmp(r->line, "POST ", 5) == 0)
    {
        post = true;
        path = r->line + 5;
    }
    else
    {
        send_text(sock, "405 Method Not Allowed", "text/plain", "method not allowed", 18);
        return;
    }
    end = strchr(path, ' ');
    if (end)
    {
        *end = '\0';
    }
    query = strchr(path, '?');
    if (query)
    {
        *query++ = '\0';
    }

    /* the URL API has its own secret, no login */
    if (!post && strcmp(path, "/cmd") == 0)
    {
        url_cmd(sock, query ? query : "");
        return;
    }

    if (!authorized(r))
    {
        static const char msg[] = "Login required";
        send_head(sock, "401 Unauthorized", "text/plain", sizeof(msg) - 1u, true);
        (void)w5500_send(sock, (const uint8_t *)msg, sizeof(msg) - 1u);
        return;
    }

    if (!post && (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0))
    {
        send_text(sock, "200 OK", "text/html; charset=utf-8", web_index, web_index_len);
    }
    else if (!post && strcmp(path, "/api/info") == 0)    { api_info(sock); }
    else if (!post && strcmp(path, "/api/io") == 0)      { api_io(sock); }
    else if (!post && strcmp(path, "/api/config") == 0)  { api_config_get(sock); }
    else if (!post && strcmp(path, "/api/tuyaqr") == 0)
    {
        sb_t sb;
        sb_init(&sb, s_out, sizeof(s_out));
        if (tuya_bind_svg(&sb))
        {
            send_text(sock, "200 OK", "image/svg+xml", sb.buf, sb.len);
        }
        else
        {
            send_text(sock, "404 Not Found", "text/plain", "no binding code yet", 19);
        }
    }
    else if (post && strcmp(path, "/api/config") == 0)   { api_config_post(sock, r->body); }
    else if (post && strcmp(path, "/api/do") == 0)       { api_do(sock, r->body); }
    else if (post && strcmp(path, "/api/ao") == 0)       { api_ao(sock, r->body); }
    else if (post && strcmp(path, "/api/reboot") == 0)
    {
        ok_json(sock);
        s_reboot = true;
        s_reboot_at = millis();
    }
    else if (post && strcmp(path, "/api/factory") == 0)
    {
        settings_t *d = &s_edit.s;
        settings_defaults(d);
        if (settings_save(d))
        {
            ok_json(sock);
            s_reboot = true;
            s_reboot_at = millis();
        }
        else
        {
            send_text(sock, "500 Internal Server Error", "text/plain", "EEPROM write failed", 19);
        }
    }
    else
    {
        send_text(sock, "404 Not Found", "text/plain", "not found", 9);
    }
    memset(r->body, 0, sizeof(r->body));    /* do not keep passwords around */
    memset(r->auth, 0, sizeof(r->auth));
}

/* ---- request parser ----------------------------------------------------------------- */

static bool feed(request_t *r, char c)
{
    switch (r->st)
    {
        case RQ_LINE:
            if (c == '\n')
            {
                r->line[r->line_len] = '\0';
                r->st = RQ_HEADER;
            }
            else if (c != '\r' && r->line_len < LINE_MAX_HTTP - 1u)
            {
                r->line[r->line_len++] = c;
            }
            break;

        case RQ_HEADER:
            if (c == '\n')
            {
                if (r->hdr_len == 0)
                {
                    r->st = (r->content_len > 0) ? RQ_BODY : RQ_DONE;
                    return r->st == RQ_DONE;
                }
                r->hdr[r->hdr_len] = '\0';
                if (str_istarts(r->hdr, "content-length:"))
                {
                    uint32_t v = 0;
                    const char *p = r->hdr + 15;
                    while (*p == ' ')
                    {
                        p++;
                    }
                    while (*p >= '0' && *p <= '9' && v < 65535u)
                    {
                        v = v * 10u + (uint32_t)(*p++ - '0');
                    }
                    r->content_len = (uint16_t)((v > 65535u) ? 65535u : v);
                }
                else if (str_istarts(r->hdr, "authorization: basic "))
                {
                    strncpy(r->auth, r->hdr + 21, sizeof(r->auth) - 1u);
                    r->auth[sizeof(r->auth) - 1u] = '\0';
                }
                r->hdr_len = 0;
            }
            else if (c != '\r' && r->hdr_len < HDR_MAX - 1u)
            {
                r->hdr[r->hdr_len++] = c;
            }
            break;

        case RQ_BODY:
            if (r->body_len < BODY_MAX - 1u)
            {
                r->body[r->body_len++] = c;
            }
            if (++r->body_rx >= r->content_len)
            {
                r->st = RQ_DONE;
                return true;
            }
            break;

        default:
            break;
    }
    return false;
}

void http_reset(void)
{
    memset(s_req, 0, sizeof(s_req));
}

void http_poll(void)
{
    static const uint8_t socks[2] = { SOCK_HTTP0, SOCK_HTTP1 };
    uint8_t rx[128];
    uint16_t n;

    if (s_reboot && (millis() - s_reboot_at) >= REBOOT_DELAY)
    {
        NVIC_SystemReset();
    }

    for (uint8_t i = 0; i < 2; i++)
    {
        uint8_t sock = socks[i];
        request_t *r = &s_req[i];

        w5500_serve(sock, CFG_HTTP_PORT);
        if (!w5500_connected(sock))
        {
            if (r->st != RQ_LINE || r->line_len != 0)
            {
                memset(r, 0, sizeof(*r));
            }
            continue;
        }

        while ((n = w5500_recv(sock, rx, sizeof(rx))) > 0)
        {
            bool done = false;

            for (uint16_t k = 0; k < n && !done; k++)
            {
                done = feed(r, (char)rx[k]);
            }
            if (done)
            {
                handle(sock, r);
                w5500_disconnect(sock);
                /* clean at once: the next client may land on this socket
                 * before a poll ever sees it disconnected */
                memset(r, 0, sizeof(*r));
                break;
            }
        }
    }
}
