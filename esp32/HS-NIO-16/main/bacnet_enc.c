/**
  ******************************************************************************
  * @file    bacnet_enc.c
  * @brief   BACnet tag encoding / decoding. See bacnet_enc.h.
  *          All multi-byte values are big-endian ("network order").
  ******************************************************************************
  */
#include "bacnet_enc.h"
#include <string.h>

/* =================================================================== writer */

void bw_init(bacw_t *w, uint8_t *buf, uint16_t max)
{
    w->buf = buf;
    w->len = 0;
    w->max = max;
    w->overflow = false;
}

void bw_byte(bacw_t *w, uint8_t b)
{
    if (w->len < w->max)
    {
        w->buf[w->len++] = b;
    }
    else
    {
        w->overflow = true;
    }
}

void bw_bytes(bacw_t *w, const uint8_t *p, uint16_t n)
{
    while (n--)
    {
        bw_byte(w, *p++);
    }
}

static void bw_be(bacw_t *w, uint32_t v, uint8_t n)
{
    while (n--)
    {
        bw_byte(w, (uint8_t)(v >> (n * 8u)));
    }
}

/* smallest number of bytes that holds v (at least 1) */
static uint8_t uint_size(uint32_t v)
{
    return (v < 0x100u) ? 1u : (v < 0x10000u) ? 2u : (v < 0x1000000u) ? 3u : 4u;
}

/* tag numbers 0..14 fit the upper nibble, larger ones go in an extra byte */
static void tag_byte(bacw_t *w, uint8_t num, uint8_t low)
{
    if (num < 15u)
    {
        bw_byte(w, (uint8_t)((num << 4) | low));
    }
    else
    {
        bw_byte(w, (uint8_t)(0xF0u | low));
        bw_byte(w, num);
    }
}

void enc_tag(bacw_t *w, uint8_t num, bool context, uint32_t len)
{
    uint8_t cls = context ? 0x08u : 0x00u;

    if (len <= 4u)
    {
        tag_byte(w, num, (uint8_t)(cls | len));
        return;
    }
    tag_byte(w, num, (uint8_t)(cls | 5u));      /* extended length follows */
    if (len <= 253u)
    {
        bw_byte(w, (uint8_t)len);
    }
    else if (len <= 65535u)
    {
        bw_byte(w, 254u);
        bw_be(w, len, 2);
    }
    else
    {
        bw_byte(w, 255u);
        bw_be(w, len, 4);
    }
}

void enc_opening(bacw_t *w, uint8_t num)
{
    tag_byte(w, num, 0x0Eu);    /* context + 6 */
}

void enc_closing(bacw_t *w, uint8_t num)
{
    tag_byte(w, num, 0x0Fu);    /* context + 7 */
}

void enc_null(bacw_t *w)
{
    enc_tag(w, TAG_NULL, false, 0);
}

void enc_boolean(bacw_t *w, bool v)
{
    /* application Boolean carries its value in the length field, no content */
    enc_tag(w, TAG_BOOLEAN, false, v ? 1u : 0u);
}

void enc_unsigned(bacw_t *w, uint32_t v)
{
    uint8_t n = uint_size(v);
    enc_tag(w, TAG_UNSIGNED, false, n);
    bw_be(w, v, n);
}

void enc_enumerated(bacw_t *w, uint32_t v)
{
    uint8_t n = uint_size(v);
    enc_tag(w, TAG_ENUMERATED, false, n);
    bw_be(w, v, n);
}

void enc_real(bacw_t *w, float v)
{
    uint32_t bits;
    memcpy(&bits, &v, 4);       /* IEEE-754 single, sent big-endian */
    enc_tag(w, TAG_REAL, false, 4);
    bw_be(w, bits, 4);
}

void enc_oid(bacw_t *w, uint16_t type, uint32_t instance)
{
    enc_tag(w, TAG_OBJECT_ID, false, 4);
    bw_be(w, ((uint32_t)type << 22) | (instance & BACNET_MAX_INSTANCE), 4);
}

void enc_charstr(bacw_t *w, const char *s)
{
    uint16_t n = (uint16_t)strlen(s);
    enc_tag(w, TAG_CHARACTER_STRING, false, n + 1u);
    bw_byte(w, 0);              /* character set 0 = UTF-8 */
    bw_bytes(w, (const uint8_t *)s, n);
}

void enc_bitstring(bacw_t *w, const uint8_t *bits, uint8_t nbits)
{
    uint8_t nbytes = (uint8_t)((nbits + 7u) / 8u);
    uint8_t unused = (uint8_t)(nbytes * 8u - nbits);

    enc_tag(w, TAG_BIT_STRING, false, nbytes + 1u);
    bw_byte(w, unused);         /* first content byte: unused bits in the last byte */
    for (uint8_t i = 0; i < nbytes; i++)
    {
        uint8_t b = bits[i];
        if (i == nbytes - 1u)
        {
            b &= (uint8_t)(0xFFu << unused);
        }
        bw_byte(w, b);
    }
}

void enc_ctx_unsigned(bacw_t *w, uint8_t num, uint32_t v)
{
    uint8_t n = uint_size(v);
    enc_tag(w, num, true, n);
    bw_be(w, v, n);
}

void enc_ctx_oid(bacw_t *w, uint8_t num, uint16_t type, uint32_t instance)
{
    enc_tag(w, num, true, 4);
    bw_be(w, ((uint32_t)type << 22) | (instance & BACNET_MAX_INSTANCE), 4);
}

/* =================================================================== reader */

void br_init(bacr_t *r, const uint8_t *p, uint16_t len)
{
    r->p = p;
    r->len = len;
    r->pos = 0;
}

bool br_more(const bacr_t *r)
{
    return r->pos < r->len;
}

static uint16_t br_left(const bacr_t *r)
{
    return (uint16_t)(r->len - r->pos);
}

/* bytes of content behind the tag */
static uint32_t content_len(const bactag_t *t)
{
    if (t->opening || t->closing || (!t->context && t->num == TAG_BOOLEAN))
    {
        return 0;
    }
    return t->lvt;
}

bool dec_tag(bacr_t *r, bactag_t *t)
{
    uint8_t b;

    if (br_left(r) < 1u)
    {
        return false;
    }
    b = r->p[r->pos++];
    t->num = (uint8_t)(b >> 4);
    t->context = (b & 0x08u) != 0;
    t->lvt = b & 0x07u;
    t->opening = t->context && t->lvt == 6u;
    t->closing = t->context && t->lvt == 7u;

    if (t->num == 15u)
    {
        if (br_left(r) < 1u)
        {
            return false;
        }
        t->num = r->p[r->pos++];
    }

    if (t->opening || t->closing)
    {
        t->lvt = 0;
    }
    else if (t->lvt == 5u)
    {
        if (br_left(r) < 1u)
        {
            return false;
        }
        t->lvt = r->p[r->pos++];
        if (t->lvt >= 254u)
        {
            uint8_t n = (t->lvt == 254u) ? 2u : 4u;
            if (br_left(r) < n)
            {
                return false;
            }
            t->lvt = 0;
            while (n--)
            {
                t->lvt = (t->lvt << 8) | r->p[r->pos++];
            }
        }
    }
    return content_len(t) <= br_left(r);
}

bool peek_tag(const bacr_t *r, bactag_t *t)
{
    bacr_t c = *r;
    return dec_tag(&c, t);
}

bool dec_opening(bacr_t *r, uint8_t num)
{
    bacr_t c = *r;
    bactag_t t;

    if (dec_tag(&c, &t) && t.opening && t.num == num)
    {
        *r = c;
        return true;
    }
    return false;
}

bool dec_closing(bacr_t *r, uint8_t num)
{
    bacr_t c = *r;
    bactag_t t;

    if (dec_tag(&c, &t) && t.closing && t.num == num)
    {
        *r = c;
        return true;
    }
    return false;
}

static bool read_uint(bacr_t *r, uint32_t len, uint32_t *v)
{
    if (len < 1u || len > 4u)
    {
        return false;
    }
    *v = 0;
    while (len--)
    {
        *v = (*v << 8) | r->p[r->pos++];
    }
    return true;
}

bool dec_ctx_unsigned(bacr_t *r, uint8_t num, uint32_t *v)
{
    bacr_t c = *r;
    bactag_t t;

    if (!dec_tag(&c, &t) || !t.context || t.opening || t.closing || t.num != num ||
        !read_uint(&c, t.lvt, v))
    {
        return false;
    }
    *r = c;
    return true;
}

bool dec_ctx_oid(bacr_t *r, uint8_t num, uint16_t *type, uint32_t *instance)
{
    bacr_t c = *r;
    bactag_t t;
    uint32_t v;

    if (!dec_tag(&c, &t) || !t.context || t.opening || t.closing || t.num != num ||
        t.lvt != 4u || !read_uint(&c, 4, &v))
    {
        return false;
    }
    *type = (uint16_t)(v >> 22);
    *instance = v & BACNET_MAX_INSTANCE;
    *r = c;
    return true;
}

static bool read_charstr(bacr_t *r, uint32_t len, bacval_t *v)
{
    if (len < 1u)
    {
        return false;
    }
    v->type = TAG_CHARACTER_STRING;
    v->charset = r->p[r->pos];
    v->str = (const char *)&r->p[r->pos + 1u];
    v->str_len = (uint16_t)(len - 1u);
    r->pos = (uint16_t)(r->pos + len);
    return true;
}

bool dec_ctx_charstr(bacr_t *r, uint8_t num, bacval_t *v)
{
    bacr_t c = *r;
    bactag_t t;

    if (!dec_tag(&c, &t) || !t.context || t.opening || t.closing || t.num != num ||
        !read_charstr(&c, t.lvt, v))
    {
        return false;
    }
    *r = c;
    return true;
}

bool dec_app_value(bacr_t *r, bacval_t *v)
{
    bactag_t t;
    uint32_t u;

    memset(v, 0, sizeof(*v));
    if (!dec_tag(r, &t) || t.context)
    {
        return false;
    }
    v->type = t.num;

    switch (t.num)
    {
        case TAG_NULL:
            return t.lvt == 0;

        case TAG_BOOLEAN:
            v->b = t.lvt != 0;
            return true;

        case TAG_UNSIGNED:
        case TAG_ENUMERATED:
            return read_uint(r, t.lvt, &v->u);

        case TAG_SIGNED:
            if (!read_uint(r, t.lvt, &u))
            {
                return false;
            }
            /* sign-extend from the received width */
            if (t.lvt < 4u && (u & (1u << (t.lvt * 8u - 1u))))
            {
                u |= 0xFFFFFFFFu << (t.lvt * 8u);
            }
            v->i = (int32_t)u;
            return true;

        case TAG_REAL:
            if (t.lvt != 4u || !read_uint(r, 4, &u))
            {
                return false;
            }
            memcpy(&v->r, &u, 4);
            return true;

        case TAG_CHARACTER_STRING:
            return read_charstr(r, t.lvt, v);

        case TAG_OBJECT_ID:
            if (t.lvt != 4u || !read_uint(r, 4, &u))
            {
                return false;
            }
            v->type_oid = (uint16_t)(u >> 22);
            v->inst_oid = u & BACNET_MAX_INSTANCE;
            return true;

        default:
            /* a type no property here takes: skip it, the caller answers invalid-data-type */
            r->pos = (uint16_t)(r->pos + t.lvt);
            return true;
    }
}
