/**
  ******************************************************************************
  * @file    util.h
  * @brief   Small text helpers: bounded string builder, number / IP / MAC
  *          parsing, URL form decoding.
  ******************************************************************************
  */
#ifndef __UTIL_H
#define __UTIL_H

#include "main.h"
#include <stddef.h>

/* bounded string builder: never overflows, always 0-terminated */
typedef struct
{
    char    *buf;
    uint16_t size;
    uint16_t len;
} sb_t;

void sb_init(sb_t *sb, char *buf, uint16_t size);
void sb_str(sb_t *sb, const char *s);
void sb_chr(sb_t *sb, char c);
void sb_u32(sb_t *sb, uint32_t v);
void sb_i32(sb_t *sb, int32_t v);
void sb_hex8(sb_t *sb, uint8_t v);
void sb_ip(sb_t *sb, const uint8_t ip[4]);
void sb_mac(sb_t *sb, const uint8_t mac[6], char sep);
void sb_json_str(sb_t *sb, const char *s);     /* "..." with escapes */

bool parse_u32(const char *s, uint32_t max, uint32_t *out);
bool parse_ip(const char *s, uint8_t ip[4]);
bool parse_mac(const char *s, uint8_t mac[6]);

/* value of key in "a=1&b=2", URL-decoded. false if absent. */
bool form_get(const char *q, const char *key, char *val, uint16_t max);

/* calls fn(key, value) for every pair in "a=1&b=2" (both URL-decoded) */
typedef void (*form_cb_t)(const char *key, const char *val, void *ctx);
void form_each(const char *q, form_cb_t fn, void *ctx);

bool str_ieq(const char *a, const char *b);             /* case-insensitive equal */
bool str_istarts(const char *s, const char *prefix);    /* case-insensitive prefix */
bool str_eq_ct(const char *a, const char *b);           /* constant-time equal */

#endif /* __UTIL_H */
