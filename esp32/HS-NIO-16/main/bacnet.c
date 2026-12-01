/**
  ******************************************************************************
  * @file    bacnet.c
  * @brief   BACnet/IP server. See bacnet.h.
  ******************************************************************************
  */
#include "bacnet.h"
#include "bacnet_enc.h"
#include "bacnet_obj.h"
#include "w5500.h"
#include "settings.h"
#include <string.h>

/* ---- BVLC (Annex J.2) ---- */
#define BVLC_TYPE_BIP               0x81u
#define BVLC_RESULT                 0x00u
#define BVLC_WRITE_BDT              0x01u
#define BVLC_READ_BDT               0x02u
#define BVLC_REGISTER_FD            0x05u
#define BVLC_READ_FDT               0x06u
#define BVLC_DELETE_FDT_ENTRY       0x08u
#define BVLC_DISTRIBUTE_BROADCAST   0x09u
#define BVLC_FORWARDED_NPDU         0x04u
#define BVLC_ORIGINAL_UNICAST       0x0Au
#define BVLC_ORIGINAL_BROADCAST     0x0Bu

/* ---- NPDU control bits (clause 6.2.2) ---- */
#define NPDU_VERSION                0x01u
#define NPDU_NETWORK_MSG            0x80u
#define NPDU_DNET                   0x20u
#define NPDU_SNET                   0x08u
#define NPDU_GLOBAL_DNET            0xFFFFu

/* ---- confirmed request header bits (clause 20.1.2) ---- */
#define APDU_SEGMENTED              0x08u

#define REJECT_PARAMETER_OUT_OF_RANGE 6u
#define REJECT_TOO_MANY_ARGUMENTS   7u

#define BUF_SIZE                    1536u   /* BVLC 10 + NPDU <= 25 + APDU 1476 */
#define RX_PER_POLL                 4u      /* datagrams handled per main loop pass */
#define REBOOT_DELAY_MS             200u    /* after the ReinitializeDevice ACK */

/* where a request came from = where its answer goes */
typedef struct
{
    uint8_t  ip[4];
    uint16_t port;
    uint16_t snet;          /* 0 = sender on our own network (no routing info) */
    uint8_t  slen;
    uint8_t  sadr[7];
} bac_addr_t;

typedef enum
{
    R_OK = 0,               /* acknowledgement written */
    R_ERROR,                /* answer with an Error PDU (e) */
    R_REJECT                /* answer with a Reject PDU (reason) */
} result_t;

static uint8_t  s_rx[BUF_SIZE];
static uint8_t  s_tx[BUF_SIZE];
static bool     s_reboot;
static uint32_t s_reboot_at;

/* ======================================================= sending datagrams */

/* BVLC + NPDU header. dnet 0 = no destination network field (local). */
static void pdu_start(bacw_t *w, uint8_t bvlc_func, uint16_t dnet, uint8_t dlen, const uint8_t *dadr)
{
    bw_init(w, s_tx, sizeof(s_tx));
    bw_byte(w, BVLC_TYPE_BIP);
    bw_byte(w, bvlc_func);
    bw_byte(w, 0);                  /* length, filled in by pdu_send() */
    bw_byte(w, 0);

    bw_byte(w, NPDU_VERSION);
    if (dnet == 0)
    {
        bw_byte(w, 0x00);           /* normal priority, no routing info */
        return;
    }
    bw_byte(w, NPDU_DNET);
    bw_byte(w, (uint8_t)(dnet >> 8));
    bw_byte(w, (uint8_t)dnet);
    bw_byte(w, dlen);
    bw_bytes(w, dadr, dlen);
    bw_byte(w, 0xFF);               /* hop count */
}

static void pdu_send(bacw_t *w, const uint8_t ip[4], uint16_t port)
{
    if (w->overflow)
    {
        return;
    }
    s_tx[2] = (uint8_t)(w->len >> 8);
    s_tx[3] = (uint8_t)w->len;
    (void)w5500_udp_send(BACNET_SOCKET, ip, port, s_tx, w->len);
}

/* answer to a: unicast back, through the router that sent it if any */
static void reply_start(bacw_t *w, const bac_addr_t *a)
{
    pdu_start(w, BVLC_ORIGINAL_UNICAST, a->snet, a->slen, a->sadr);
}

/* broadcast on our subnet; global = also through routers to every network */
static void broadcast_start(bacw_t *w, bool global)
{
    pdu_start(w, BVLC_ORIGINAL_BROADCAST, global ? NPDU_GLOBAL_DNET : 0u, 0, NULL);
}

static void broadcast_send(bacw_t *w)
{
    uint8_t bc[4];

    w5500_broadcast_ip(bc);
    pdu_send(w, bc, g_settings.udps_port);
}

/* ================================================== unconfirmed services */

static void send_i_am(const bac_addr_t *to)
{
    bacw_t w;

    broadcast_start(&w, to && to->snet != 0);   /* asked from another network: go global */
    bw_byte(&w, PDU_UNCONFIRMED_REQUEST);
    bw_byte(&w, SERVICE_I_AM);
    enc_oid(&w, OBJ_DEVICE, obj_device_instance());
    enc_unsigned(&w, BACNET_MAX_APDU);
    enc_enumerated(&w, SEGMENTATION_NONE);
    enc_unsigned(&w, BACNET_VENDOR_ID);
    broadcast_send(&w);

    /* a client on another UDP port (e.g. YABE when 47808 is taken on the PC)
     * never sees broadcasts to 47808: give it its own copy */
    if (to && to->port != g_settings.udps_port)
    {
        s_tx[1] = BVLC_ORIGINAL_UNICAST;
        pdu_send(&w, to->ip, to->port);
    }
}

/* the device range of Who-Is / Who-Has: both limits or neither */
static bool in_range(bacr_t *r)
{
    uint32_t lo, hi, me = obj_device_instance();

    if (!dec_ctx_unsigned(r, 0, &lo))
    {
        return true;
    }
    return dec_ctx_unsigned(r, 1, &hi) && me >= lo && me <= hi;
}

static void who_is(bacr_t *r, const bac_addr_t *a)
{
    if (in_range(r))
    {
        send_i_am(a);
    }
}

static void who_has(bacr_t *r, const bac_addr_t *a)
{
    uint16_t type;
    uint32_t inst;
    bacval_t name;
    bacw_t w;

    if (!in_range(r))
    {
        return;
    }
    if (dec_ctx_oid(r, 2, &type, &inst))
    {
        if (!obj_exists(type, inst))
        {
            return;
        }
    }
    else if (!dec_ctx_charstr(r, 3, &name) || name.charset != 0 ||
             !obj_find_name(name.str, name.str_len, &type, &inst))
    {
        return;
    }

    broadcast_start(&w, a->snet != 0);
    bw_byte(&w, PDU_UNCONFIRMED_REQUEST);
    bw_byte(&w, SERVICE_I_HAVE);
    enc_oid(&w, OBJ_DEVICE, obj_device_instance());
    enc_oid(&w, type, inst);
    enc_charstr(&w, obj_name(type, inst));
    broadcast_send(&w);
}

/* ==================================================== confirmed services */

/* Device instance 4194303 means "whichever device receives this" */
static void fix_wildcard(uint16_t type, uint32_t *inst)
{
    if (type == OBJ_DEVICE && *inst == BACNET_MAX_INSTANCE)
    {
        *inst = obj_device_instance();
    }
}

static void ack_header(bacw_t *w, uint8_t invoke, uint8_t service)
{
    bw_byte(w, PDU_COMPLEX_ACK);
    bw_byte(w, invoke);
    bw_byte(w, service);
}

/*   ReadProperty-Request: [0] objectIdentifier, [1] propertyIdentifier, [2] propertyArrayIndex OPT
 *   ReadProperty-ACK:     the same, then [3] { propertyValue } */
static result_t read_property(bacr_t *r, bacw_t *w, uint8_t invoke, bac_err_t *e, uint8_t *reason)
{
    uint16_t type;
    uint32_t inst, prop, index = BACNET_ARRAY_ALL;

    if (!dec_ctx_oid(r, 0, &type, &inst) || !dec_ctx_unsigned(r, 1, &prop))
    {
        *reason = REJECT_MISSING_REQUIRED_PARAMETER;
        return R_REJECT;
    }
    (void)dec_ctx_unsigned(r, 2, &index);
    if (br_more(r))
    {
        *reason = REJECT_TOO_MANY_ARGUMENTS;
        return R_REJECT;
    }
    fix_wildcard(type, &inst);

    ack_header(w, invoke, SERVICE_READ_PROPERTY);
    enc_ctx_oid(w, 0, type, inst);
    enc_ctx_unsigned(w, 1, prop);
    if (index != BACNET_ARRAY_ALL)
    {
        enc_ctx_unsigned(w, 2, index);
    }
    enc_opening(w, 3);
    if (!obj_read(type, inst, prop, index, w, e))
    {
        return R_ERROR;
    }
    enc_closing(w, 3);
    return R_OK;
}

/* One result of ReadPropertyMultiple-ACK:
 *   [2] propertyIdentifier, [3] propertyArrayIndex OPT,
 *   then [4] { value }  or  [5] { error-class, error-code } */
static void rpm_result(bacw_t *w, uint16_t type, uint32_t inst, uint32_t prop, uint32_t index)
{
    uint16_t mark;
    bool overflow;
    bac_err_t e;

    enc_ctx_unsigned(w, 2, prop);
    if (index != BACNET_ARRAY_ALL)
    {
        enc_ctx_unsigned(w, 3, index);
    }
    mark = w->len;
    overflow = w->overflow;

    enc_opening(w, 4);
    if (obj_read(type, inst, prop, index, w, &e))
    {
        enc_closing(w, 4);
        return;
    }
    /* take back the opening tag and whatever was half written */
    w->len = mark;
    w->overflow = overflow;
    enc_opening(w, 5);
    enc_enumerated(w, e.cls);
    enc_enumerated(w, e.code);
    enc_closing(w, 5);
}

/*   ReadPropertyMultiple-Request: list of
 *     [0] objectIdentifier, [1] { list of [0] propertyIdentifier, [1] propertyArrayIndex OPT }
 *   ReadPropertyMultiple-ACK: list of
 *     [0] objectIdentifier, [1] { list of rpm_result() }
 * ALL / REQUIRED / OPTIONAL expand to the object's property list. */
static result_t read_property_multiple(bacr_t *r, bacw_t *w, uint8_t invoke, uint8_t *reason)
{
    if (!br_more(r))
    {
        *reason = REJECT_MISSING_REQUIRED_PARAMETER;
        return R_REJECT;
    }
    ack_header(w, invoke, SERVICE_READ_PROPERTY_MULTIPLE);

    while (br_more(r))
    {
        uint16_t type;
        uint32_t inst;

        if (!dec_ctx_oid(r, 0, &type, &inst) || !dec_opening(r, 1))
        {
            *reason = REJECT_MISSING_REQUIRED_PARAMETER;
            return R_REJECT;
        }
        fix_wildcard(type, &inst);
        enc_ctx_oid(w, 0, type, inst);
        enc_opening(w, 1);

        while (!dec_closing(r, 1))
        {
            uint32_t prop, index = BACNET_ARRAY_ALL;

            if (!dec_ctx_unsigned(r, 0, &prop))
            {
                *reason = REJECT_INVALID_TAG;
                return R_REJECT;
            }
            (void)dec_ctx_unsigned(r, 1, &index);

            if (prop == PROP_ALL || prop == PROP_REQUIRED || prop == PROP_OPTIONAL)
            {
                uint8_t n;
                const uint16_t *ids = obj_prop_list(type, prop, &n);

                if (!obj_exists(type, inst))
                {
                    rpm_result(w, type, inst, prop, BACNET_ARRAY_ALL);  /* -> unknown-object */
                    continue;
                }
                for (uint8_t k = 0; k < n; k++)
                {
                    rpm_result(w, type, inst, ids[k], BACNET_ARRAY_ALL);
                }
            }
            else
            {
                rpm_result(w, type, inst, prop, index);
            }
        }
        enc_closing(w, 1);
    }
    return R_OK;
}

/*   WriteProperty-Request: [0] objectIdentifier, [1] propertyIdentifier,
 *     [2] propertyArrayIndex OPT, [3] { propertyValue }, [4] priority OPT (1..16) */
static result_t write_property(bacr_t *r, bacw_t *w, uint8_t invoke, bac_err_t *e, uint8_t *reason)
{
    uint16_t type;
    uint32_t inst, prop, index = BACNET_ARRAY_ALL, priority = 16;
    bacval_t v;

    if (!dec_ctx_oid(r, 0, &type, &inst) || !dec_ctx_unsigned(r, 1, &prop))
    {
        *reason = REJECT_MISSING_REQUIRED_PARAMETER;
        return R_REJECT;
    }
    (void)dec_ctx_unsigned(r, 2, &index);
    if (!dec_opening(r, 3) || !dec_app_value(r, &v) || !dec_closing(r, 3))
    {
        *reason = REJECT_INVALID_TAG;
        return R_REJECT;
    }
    if (dec_ctx_unsigned(r, 4, &priority) && (priority < 1u || priority > 16u))
    {
        *reason = REJECT_PARAMETER_OUT_OF_RANGE;
        return R_REJECT;
    }
    fix_wildcard(type, &inst);

    if (!obj_write(type, inst, prop, index, &v, (uint8_t)priority, e))
    {
        return R_ERROR;
    }
    bw_byte(w, PDU_SIMPLE_ACK);
    bw_byte(w, invoke);
    bw_byte(w, SERVICE_WRITE_PROPERTY);
    return R_OK;
}

/*   ReinitializeDevice-Request: [0] reinitializedStateOfDevice, [1] password OPT */
static result_t reinitialize_device(bacr_t *r, bacw_t *w, uint8_t invoke, bac_err_t *e, uint8_t *reason)
{
    const char *password = g_settings.web_pass;
    uint32_t state;
    bacval_t pw;
    bool has_pw;

    if (!dec_ctx_unsigned(r, 0, &state))
    {
        *reason = REJECT_MISSING_REQUIRED_PARAMETER;
        return R_REJECT;
    }
    has_pw = dec_ctx_charstr(r, 1, &pw);

    if (password[0] != '\0' &&
        (!has_pw || pw.str_len != strlen(password) || memcmp(pw.str, password, pw.str_len) != 0))
    {
        e->cls = ERR_CLASS_SECURITY;
        e->code = ERR_CODE_PASSWORD_FAILURE;
        return R_ERROR;
    }
    if (state != REINIT_COLDSTART && state != REINIT_WARMSTART)
    {
        e->cls = ERR_CLASS_SERVICES;
        e->code = ERR_CODE_SERVICE_REQUEST_DENIED;
        return R_ERROR;
    }

    bw_byte(w, PDU_SIMPLE_ACK);
    bw_byte(w, invoke);
    bw_byte(w, SERVICE_REINITIALIZE_DEVICE);
    s_reboot = true;            /* after the ACK is out */
    s_reboot_at = millis();
    return R_OK;
}

/* max-APDU-length-accepted code of a request (clause 20.1.2.5) -> bytes */
static uint16_t max_apdu_of(uint8_t code)
{
    static const uint16_t sizes[] = { 50, 128, 206, 480, 1024, 1476 };
    uint16_t n = (code < 6u) ? sizes[code] : 480u;

    return (n < BACNET_MAX_APDU) ? n : BACNET_MAX_APDU;
}

/* Confirmed-Request PDU:
 *   [0x0? type|SEG|MOR|SA][max segs|max APDU][invoke ID]([seq][window] if SEG)[service][data] */
static void confirmed_request(const uint8_t *apdu, uint16_t len, const bac_addr_t *a)
{
    bacr_t r;
    bacw_t w;
    bac_err_t e = { ERR_CLASS_SERVICES, ERR_CODE_OTHER };
    uint8_t reason = REJECT_OTHER;
    uint8_t invoke, service;
    uint16_t apdu_start;
    result_t res;

    if (len < 4u)
    {
        return;
    }
    invoke = apdu[2];

    reply_start(&w, a);
    apdu_start = w.len;

    if (apdu[0] & APDU_SEGMENTED)
    {
        /* a segmented request: we cannot reassemble it */
        bw_byte(&w, PDU_ABORT | 0x01u);      /* SRV = 1: sent by the server */
        bw_byte(&w, invoke);
        bw_byte(&w, ABORT_SEGMENTATION_NOT_SUPPORTED);
        pdu_send(&w, a->ip, a->port);
        return;
    }

    service = apdu[3];
    br_init(&r, apdu + 4, (uint16_t)(len - 4u));
    w.max = (uint16_t)(apdu_start + max_apdu_of(apdu[1] & 0x0Fu));

    switch (service)
    {
        case SERVICE_READ_PROPERTY:          res = read_property(&r, &w, invoke, &e, &reason); break;
        case SERVICE_READ_PROPERTY_MULTIPLE: res = read_property_multiple(&r, &w, invoke, &reason); break;
        case SERVICE_WRITE_PROPERTY:         res = write_property(&r, &w, invoke, &e, &reason); break;
        case SERVICE_REINITIALIZE_DEVICE:    res = reinitialize_device(&r, &w, invoke, &e, &reason); break;
        default:
            reason = REJECT_UNRECOGNIZED_SERVICE;
            res = R_REJECT;
            break;
    }

    if (res == R_OK && !w.overflow)
    {
        pdu_send(&w, a->ip, a->port);
        return;
    }

    /* replace whatever was started with the short negative answer */
    w.len = apdu_start;
    w.overflow = false;
    if (res == R_OK)
    {
        /* too long for the client's max APDU, and we do not segment */
        bw_byte(&w, PDU_ABORT | 0x01u);
        bw_byte(&w, invoke);
        bw_byte(&w, ABORT_SEGMENTATION_NOT_SUPPORTED);
    }
    else if (res == R_ERROR)
    {
        bw_byte(&w, PDU_ERROR);
        bw_byte(&w, invoke);
        bw_byte(&w, service);
        enc_enumerated(&w, e.cls);
        enc_enumerated(&w, e.code);
    }
    else
    {
        bw_byte(&w, PDU_REJECT);
        bw_byte(&w, invoke);
        bw_byte(&w, reason);
    }
    pdu_send(&w, a->ip, a->port);
}

static void handle_apdu(const uint8_t *apdu, uint16_t len, const bac_addr_t *a)
{
    bacr_t r;

    if (len < 2u)
    {
        return;
    }
    switch (apdu[0] & 0xF0u)
    {
        case PDU_CONFIRMED_REQUEST:
            confirmed_request(apdu, len, a);
            break;

        case PDU_UNCONFIRMED_REQUEST:
            br_init(&r, apdu + 2, (uint16_t)(len - 2u));
            if (apdu[1] == SERVICE_WHO_IS)
            {
                who_is(&r, a);
            }
            else if (apdu[1] == SERVICE_WHO_HAS)
            {
                who_has(&r, a);
            }
            /* other unconfirmed services (I-Am of other devices, time sync...) are ignored */
            break;

        default:
            break;      /* ACKs / errors: we never send requests */
    }
}

/* =========================================================== network layer */

/* NPDU: [version][control]([DNET:2][DLEN][DADR])([SNET:2][SLEN][SADR])([hop count])[APDU] */
static void handle_npdu(const uint8_t *p, uint16_t len, bac_addr_t *a)
{
    uint16_t pos = 2;
    uint8_t ctrl;
    bool for_us = true;

    if (len < 2u || p[0] != NPDU_VERSION)
    {
        return;
    }
    ctrl = p[1];

    if (ctrl & NPDU_DNET)
    {
        uint16_t dnet;

        if (len < pos + 3u)
        {
            return;
        }
        dnet = (uint16_t)((p[pos] << 8) | p[pos + 1u]);
        pos = (uint16_t)(pos + 3u + p[pos + 2u]);
        /* routed to some other network (we are not a router): only global broadcasts are ours */
        for_us = (dnet == NPDU_GLOBAL_DNET);
    }
    if (ctrl & NPDU_SNET)
    {
        if (len < pos + 3u)
        {
            return;
        }
        a->snet = (uint16_t)((p[pos] << 8) | p[pos + 1u]);
        a->slen = p[pos + 2u];
        if (a->slen == 0 || a->slen > sizeof(a->sadr) || len < pos + 3u + a->slen)
        {
            return;
        }
        memcpy(a->sadr, &p[pos + 3u], a->slen);
        pos = (uint16_t)(pos + 3u + a->slen);
    }
    if (ctrl & NPDU_DNET)
    {
        pos++;      /* hop count */
    }

    if (!for_us || (ctrl & NPDU_NETWORK_MSG) || pos >= len)
    {
        return;     /* network layer messages (router discovery...) are for routers */
    }
    handle_apdu(p + pos, (uint16_t)(len - pos), a);
}

/* BVLC functions of a BBMD / foreign device registration: we are neither,
 * so they get a BVLC-Result NAK (Annex J.2.1.1) */
static uint16_t bvlc_nak_code(uint8_t func)
{
    switch (func)
    {
        case BVLC_WRITE_BDT:            return 0x0010;
        case BVLC_READ_BDT:             return 0x0020;
        case BVLC_REGISTER_FD:          return 0x0030;
        case BVLC_READ_FDT:             return 0x0040;
        case BVLC_DELETE_FDT_ENTRY:     return 0x0050;
        case BVLC_DISTRIBUTE_BROADCAST: return 0x0060;
        default:                        return 0;
    }
}

static void handle_bvlc(const uint8_t *p, uint16_t len, const uint8_t ip[4], uint16_t port)
{
    bac_addr_t a;
    uint16_t blen, nak;

    if (len < 4u || p[0] != BVLC_TYPE_BIP)
    {
        return;
    }
    blen = (uint16_t)((p[2] << 8) | p[3]);
    if (blen < 4u || blen > len)
    {
        return;
    }

    memset(&a, 0, sizeof(a));
    memcpy(a.ip, ip, 4);
    a.port = port;

    switch (p[1])
    {
        case BVLC_ORIGINAL_UNICAST:
        case BVLC_ORIGINAL_BROADCAST:
            handle_npdu(p + 4, (uint16_t)(blen - 4u), &a);
            break;

        case BVLC_FORWARDED_NPDU:
            /* relayed by a BBMD: [original source ip:4][port:2] - answer the original */
            if (blen < 10u)
            {
                return;
            }
            memcpy(a.ip, p + 4, 4);
            a.port = (uint16_t)((p[8] << 8) | p[9]);
            handle_npdu(p + 10, (uint16_t)(blen - 10u), &a);
            break;

        default:
            nak = bvlc_nak_code(p[1]);
            if (nak)
            {
                uint8_t res[6] = { BVLC_TYPE_BIP, BVLC_RESULT, 0, 6, (uint8_t)(nak >> 8), (uint8_t)nak };
                (void)w5500_udp_send(BACNET_SOCKET, ip, port, res, sizeof(res));
            }
            break;
    }
}

/* ===================================================================== API */

void bacnet_init(void)
{
    obj_init();
}

void bacnet_link_up(void)
{
    w5500_udp_serve(BACNET_SOCKET, g_settings.udps_port);
    send_i_am(NULL);
}

void bacnet_poll(void)
{
    uint8_t ip[4];
    uint16_t port, n;

    if (s_reboot && (millis() - s_reboot_at) >= REBOOT_DELAY_MS)
    {
        NVIC_SystemReset();
    }

    w5500_udp_serve(BACNET_SOCKET, g_settings.udps_port);
    for (uint8_t k = 0; k < RX_PER_POLL; k++)
    {
        n = w5500_udp_recv(BACNET_SOCKET, s_rx, sizeof(s_rx), ip, &port);
        if (n == 0)
        {
            break;
        }
        handle_bvlc(s_rx, n, ip, port);
    }
}
