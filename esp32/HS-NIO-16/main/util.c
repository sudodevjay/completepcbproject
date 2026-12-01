/**
  ******************************************************************************
  * @file    util.c
  * @brief   See util.h.
  ******************************************************************************
  */
#include "util.h"
#include <string.h>

static const char s_hex[] = "0123456789ABCDEF";

/* ---- string builder ---------------------------------------------------------- */

void sb_init(sb_t *sb, char *buf, uint16_t size)
{
    sb->buf = buf;
    sb->size = size;
    sb->len = 0;
    buf[0] = '\0';
}

void sb_chr(sb_t *sb, char c)
{
    if (sb->len + 1u < sb->size)
    {
        sb->buf[sb->len++] = c;
        sb->buf[sb->len] = '\0';
    }
}

void sb_str(sb_t *sb, const char *s)
{
    while (*s && sb->len + 1u < sb->size)
    {
        sb->buf[sb->len++] = *s++;
    }
    sb->buf[sb->len] = '\0';
}

void sb_u32(sb_t *sb, uint32_t v)
{
    char tmp[11];
    uint8_t n = 0;

    do
    {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n)
    {
        sb_chr(sb, tmp[--n]);
    }
}

void sb_i32(sb_t *sb, int32_t v)
{
    if (v < 0)
    {
        sb_chr(sb, '-');
        sb_u32(sb, (uint32_t)(-(v + 1)) + 1u);
    }
    else
    {
        sb_u32(sb, (uint32_t)v);
    }
}

void sb_hex8(sb_t *sb, uint8_t v)
{
    sb_chr(sb, s_hex[v >> 4]);
    sb_chr(sb, s_hex[v & 0x0F]);
}

void sb_ip(sb_t *sb, const uint8_t ip[4])
{
    for (uint8_t i = 0; i < 4; i++)
    {
        if (i)
        {
            sb_chr(sb, '.');
        }
        sb_u32(sb, ip[i]);
    }
}

void sb_mac(sb_t *sb, const uint8_t mac[6], char sep)
{
    for (uint8_t i = 0; i < 6; i++)
    {
        if (i && sep)
        {
            sb_chr(sb, sep);
        }
        sb_hex8(sb, mac[i]);
    }
}

void sb_json_str(sb_t *sb, const char *s)
{
    sb_chr(sb, '"');
    for (; *s; s++)
    {
        char c = *s;
        if (c == '"' || c == '\\')
        {
            sb_chr(sb, '\\');
            sb_chr(sb, c);
        }
        else if ((uint8_t)c < 0x20)
        {
            sb_str(sb, "\\u00");
            sb_hex8(sb, (uint8_t)c);
        }
        else
        {
            sb_chr(sb, c);
        }
    }
    sb_chr(sb, '"');
}

/* ---- parsing --------------------------------------------------------------------- */

bool parse_u32(const char *s, uint32_t max, uint32_t *out)
{
    uint32_t v = 0;

    if (*s == '\0')
    {
        return false;
    }
    while (*s)
    {
        if (*s < '0' || *s > '9')
        {
            return false;
        }
        /* 64 bit: "max - digit" would wrap for a digit above a small max
         * (e.g. "7" with max 6 was accepted) */
        uint64_t n = (uint64_t)v * 10u + (uint32_t)(*s - '0');
        if (n > max)
        {
            return false;   /* would pass max */
        }
        v = (uint32_t)n;
        s++;
    }
    *out = v;
    return true;
}

bool parse_ip(const char *s, uint8_t ip[4])
{
    for (uint8_t i = 0; i < 4; i++)
    {
        uint32_t v = 0;
        uint8_t n = 0;

        while (*s >= '0' && *s <= '9' && n < 3u)
        {
            v = v * 10u + (uint32_t)(*s++ - '0');
            n++;
        }
        if (n == 0 || v > 255u)
        {
            return false;
        }
        ip[i] = (uint8_t)v;
        if (i < 3 && *s++ != '.')
        {
            return false;
        }
    }
    return *s == '\0';
}

static int8_t hex_val(char c)
{
    if (c >= '0' && c <= '9') return (int8_t)(c - '0');
    if (c >= 'A' && c <= 'F') return (int8_t)(c - 'A' + 10);
    if (c >= 'a' && c <= 'f') return (int8_t)(c - 'a' + 10);
    return -1;
}

/* "00:08:DC:4E:49:01" or with '-' */
bool parse_mac(const char *s, uint8_t mac[6])
{
    for (uint8_t i = 0; i < 6; i++)
    {
        int8_t h = hex_val(s[0]), l = hex_val(s[1]);
        if (h < 0 || l < 0)
        {
            return false;
        }
        mac[i] = (uint8_t)((h << 4) | l);
        s += 2;
        if (i < 5)
        {
            if (*s != ':' && *s != '-')
            {
                return false;
            }
            s++;
        }
    }
    return *s == '\0';
}

/* ---- URL forms -------------------------------------------------------------------- */

/* copies one URL-encoded token up to '&' / '=' / end; returns the end */
static const char *url_copy(const char *q, char stop, char *out, uint16_t max)
{
    uint16_t n = 0;

    while (*q && *q != '&' && *q != stop)
    {
        char c = *q++;
        if (c == '+')
        {
            c = ' ';
        }
        else if (c == '%' && hex_val(q[0]) >= 0 && hex_val(q[1]) >= 0)
        {
            c = (char)((hex_val(q[0]) << 4) | hex_val(q[1]));
            q += 2;
        }
        if (n + 1u < max)
        {
            out[n++] = c;
        }
    }
    out[n] = '\0';
    return q;
}

bool form_get(const char *q, const char *key, char *val, uint16_t max)
{
    size_t klen = strlen(key);

    while (q && *q)
    {
        if (strncmp(q, key, klen) == 0 && q[klen] == '=')
        {
            url_copy(q + klen + 1, '\0', val, max);
            return true;
        }
        q = strchr(q, '&');
        if (q)
        {
            q++;
        }
    }
    return false;
}

void form_each(const char *q, form_cb_t fn, void *ctx)
{
    char key[24], val[64];

    while (q && *q)
    {
        q = url_copy(q, '=', key, sizeof(key));
        if (*q == '=')
        {
            q = url_copy(q + 1, '\0', val, sizeof(val));
        }
        else
        {
            val[0] = '\0';
        }
        if (key[0])
        {
            fn(key, val, ctx);
        }
        if (*q == '&')
        {
            q++;
        }
    }
}

/* ---- strings ---------------------------------------------------------------------- */

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool str_ieq(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
    {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

bool str_istarts(const char *s, const char *prefix)
{
    while (*prefix)
    {
        if (lower(*s++) != lower(*prefix++))
        {
            return false;
        }
    }
    return true;
}

bool str_eq_ct(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    uint8_t diff = (uint8_t)(la != lb);

    for (size_t i = 0; i < la && i < lb; i++)
    {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}
