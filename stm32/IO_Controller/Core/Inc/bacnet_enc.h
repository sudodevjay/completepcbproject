/**
  ******************************************************************************
  * @file    bacnet_enc.h
  * @brief   BACnet tag encoding / decoding (ASHRAE 135 clause 20.2).
  *
  * Every value travels behind a tag byte:
  *     [tag number : 4][class : 1][length/value/type : 3]
  *   class 0 = application tag: the tag number says the data type (Real, Unsigned...)
  *   class 1 = context tag:     the tag number is the field position in the service
  *   length 0..4 inline, 5 = length in the next byte(s), 6/7 = opening/closing tag.
  *
  * The writer (bacw_t) never runs past its buffer: once full it only sets
  * overflow, so a caller checks once at the end instead of after every value.
  ******************************************************************************
  */
#ifndef __BACNET_ENC_H
#define __BACNET_ENC_H

#include "main.h"
#include "bacnet_def.h"

/* ---- writer ---- */
typedef struct
{
    uint8_t  *buf;
    uint16_t  len;
    uint16_t  max;
    bool      overflow;
} bacw_t;

void bw_init(bacw_t *w, uint8_t *buf, uint16_t max);
void bw_byte(bacw_t *w, uint8_t b);
void bw_bytes(bacw_t *w, const uint8_t *p, uint16_t n);

void enc_tag(bacw_t *w, uint8_t num, bool context, uint32_t len);
void enc_opening(bacw_t *w, uint8_t num);
void enc_closing(bacw_t *w, uint8_t num);

/* application-tagged values */
void enc_null(bacw_t *w);
void enc_boolean(bacw_t *w, bool v);
void enc_unsigned(bacw_t *w, uint32_t v);
void enc_enumerated(bacw_t *w, uint32_t v);
void enc_real(bacw_t *w, float v);
void enc_oid(bacw_t *w, uint16_t type, uint32_t instance);
void enc_charstr(bacw_t *w, const char *s);
/* bits[] MSB first: bit 0 of the BACnet bit string is bit 7 of bits[0] */
void enc_bitstring(bacw_t *w, const uint8_t *bits, uint8_t nbits);

/* context-tagged values */
void enc_ctx_unsigned(bacw_t *w, uint8_t num, uint32_t v);
void enc_ctx_oid(bacw_t *w, uint8_t num, uint16_t type, uint32_t instance);

/* ---- reader ---- */
typedef struct
{
    const uint8_t *p;
    uint16_t       len;
    uint16_t       pos;
} bacr_t;

typedef struct
{
    uint8_t   num;
    bool      context;
    bool      opening;
    bool      closing;
    uint32_t  lvt;          /* content length (application Boolean: the value) */
} bactag_t;

/* one decoded application value (WriteProperty data) */
typedef struct
{
    uint8_t   type;         /* TAG_xxx */
    bool      b;
    uint32_t  u;            /* Unsigned / Enumerated */
    int32_t   i;            /* Signed */
    float     r;            /* Real */
    uint16_t  type_oid;     /* Object Identifier */
    uint32_t  inst_oid;
    const char *str;        /* Character String (not 0-terminated) */
    uint16_t  str_len;
    uint8_t   charset;
} bacval_t;

void br_init(bacr_t *r, const uint8_t *p, uint16_t len);
bool br_more(const bacr_t *r);

/* reads a tag header (consumes it); false if the data ends first */
bool dec_tag(bacr_t *r, bactag_t *t);
/* the same without consuming */
bool peek_tag(const bacr_t *r, bactag_t *t);

/* opening / closing context tag num next? consumes it when it is */
bool dec_opening(bacr_t *r, uint8_t num);
bool dec_closing(bacr_t *r, uint8_t num);

/* context tag num with an Unsigned / Enumerated, or an Object Identifier.
 * False (nothing consumed) if the next tag is a different one. */
bool dec_ctx_unsigned(bacr_t *r, uint8_t num, uint32_t *v);
bool dec_ctx_oid(bacr_t *r, uint8_t num, uint16_t *type, uint32_t *instance);

/* context tag num with a Character String */
bool dec_ctx_charstr(bacr_t *r, uint8_t num, bacval_t *v);

/* one application-tagged value of any type */
bool dec_app_value(bacr_t *r, bacval_t *v);

#endif /* __BACNET_ENC_H */
