/**
  ******************************************************************************
  * @file    bacnet_obj.c
  * @brief   BACnet objects and their properties. See bacnet_obj.h.
  *          Structure taken from the tested BMSController (D:\Bacnet), points
  *          mapped to the I/O of this board.
  ******************************************************************************
  */
#include "bacnet_obj.h"
#include "bacnet.h"
#include "settings.h"
#include "io.h"
#include <string.h>

#define PA_SIZE         16u

/* ---- run-time state ---- */
static struct { bool oos; float pv_oos; }                                   s_ai[AI_COUNT];
/* at least one slot: AO_COUNT is 0 on the A16 v3 (no AO objects exist then) */
#define AO_SLOTS ((AO_COUNT > 0u) ? AO_COUNT : 1u)
static struct { bool oos; uint16_t used; float pa[PA_SIZE]; float relinquish; } s_ao[AO_SLOTS];
static struct { bool oos; uint8_t pv_oos; }                                 s_bi[DI_COUNT];
static struct { bool oos; uint16_t used; uint8_t pa[PA_SIZE]; uint8_t relinquish; } s_bo[DO_COUNT];

/* "AI-1" ... names of the objects without a name setting */
static char s_ai_name[AI_COUNT][6];
static char s_ao_name[AO_SLOTS][6];

/* ========================================================= property lists
 * Required properties first, then optional ones: ALL = the whole list,
 * REQUIRED = the first n_req, OPTIONAL = the rest. */

typedef struct
{
    const uint16_t *ids;
    uint8_t         n_req;
    uint8_t         n_all;
} prop_list_t;

static const uint16_t s_dev_props[] =
{
    PROP_OBJECT_IDENTIFIER, PROP_OBJECT_NAME, PROP_OBJECT_TYPE, PROP_SYSTEM_STATUS,
    PROP_VENDOR_NAME, PROP_VENDOR_IDENTIFIER, PROP_MODEL_NAME, PROP_FIRMWARE_REVISION,
    PROP_APPLICATION_SOFTWARE_VERSION, PROP_PROTOCOL_VERSION, PROP_PROTOCOL_REVISION,
    PROP_PROTOCOL_SERVICES_SUPPORTED, PROP_PROTOCOL_OBJECT_TYPES_SUPPORTED, PROP_OBJECT_LIST,
    PROP_MAX_APDU_LENGTH_ACCEPTED, PROP_SEGMENTATION_SUPPORTED, PROP_APDU_TIMEOUT,
    PROP_NUMBER_OF_APDU_RETRIES, PROP_DEVICE_ADDRESS_BINDING, PROP_DATABASE_REVISION,
    PROP_PROPERTY_LIST,
    /* optional */
    PROP_DESCRIPTION,
};

static const uint16_t s_ai_props[] =
{
    PROP_OBJECT_IDENTIFIER, PROP_OBJECT_NAME, PROP_OBJECT_TYPE, PROP_PRESENT_VALUE,
    PROP_STATUS_FLAGS, PROP_EVENT_STATE, PROP_OUT_OF_SERVICE, PROP_UNITS, PROP_PROPERTY_LIST,
    /* optional */
    PROP_DESCRIPTION, PROP_RELIABILITY,
};

static const uint16_t s_ao_props[] =
{
    PROP_OBJECT_IDENTIFIER, PROP_OBJECT_NAME, PROP_OBJECT_TYPE, PROP_PRESENT_VALUE,
    PROP_STATUS_FLAGS, PROP_EVENT_STATE, PROP_OUT_OF_SERVICE, PROP_UNITS,
    PROP_PRIORITY_ARRAY, PROP_RELINQUISH_DEFAULT, PROP_CURRENT_COMMAND_PRIORITY, PROP_PROPERTY_LIST,
    /* optional */
    PROP_DESCRIPTION, PROP_RELIABILITY,
};

static const uint16_t s_bi_props[] =
{
    PROP_OBJECT_IDENTIFIER, PROP_OBJECT_NAME, PROP_OBJECT_TYPE, PROP_PRESENT_VALUE,
    PROP_STATUS_FLAGS, PROP_EVENT_STATE, PROP_OUT_OF_SERVICE, PROP_POLARITY, PROP_PROPERTY_LIST,
    /* optional */
    PROP_DESCRIPTION, PROP_RELIABILITY, PROP_ACTIVE_TEXT, PROP_INACTIVE_TEXT,
};

static const uint16_t s_bo_props[] =
{
    PROP_OBJECT_IDENTIFIER, PROP_OBJECT_NAME, PROP_OBJECT_TYPE, PROP_PRESENT_VALUE,
    PROP_STATUS_FLAGS, PROP_EVENT_STATE, PROP_OUT_OF_SERVICE, PROP_POLARITY,
    PROP_PRIORITY_ARRAY, PROP_RELINQUISH_DEFAULT, PROP_CURRENT_COMMAND_PRIORITY, PROP_PROPERTY_LIST,
    /* optional */
    PROP_DESCRIPTION, PROP_RELIABILITY, PROP_ACTIVE_TEXT, PROP_INACTIVE_TEXT,
};

#define N(a)  ((uint8_t)(sizeof(a) / sizeof((a)[0])))

static prop_list_t props_of(uint16_t type)
{
    prop_list_t l = { NULL, 0, 0 };

    switch (type)
    {
        case OBJ_DEVICE:        l.ids = s_dev_props; l.n_all = N(s_dev_props); l.n_req = 21; break;
        case OBJ_ANALOG_INPUT:  l.ids = s_ai_props;  l.n_all = N(s_ai_props);  l.n_req = 9;  break;
        case OBJ_ANALOG_OUTPUT: l.ids = s_ao_props;  l.n_all = N(s_ao_props);  l.n_req = 12; break;
        case OBJ_BINARY_INPUT:  l.ids = s_bi_props;  l.n_all = N(s_bi_props);  l.n_req = 9;  break;
        case OBJ_BINARY_OUTPUT: l.ids = s_bo_props;  l.n_all = N(s_bo_props);  l.n_req = 12; break;
        default:                break;
    }
    return l;
}

const uint16_t *obj_prop_list(uint16_t type, uint32_t which, uint8_t *count)
{
    prop_list_t l = props_of(type);

    if (which == PROP_REQUIRED)
    {
        *count = l.n_req;
        return l.ids;
    }
    if (which == PROP_OPTIONAL)
    {
        *count = (uint8_t)(l.n_all - l.n_req);
        return l.ids ? l.ids + l.n_req : NULL;
    }
    *count = l.n_all;
    return l.ids;
}

static bool has_prop(uint16_t type, uint32_t prop)
{
    prop_list_t l = props_of(type);

    for (uint8_t i = 0; i < l.n_all; i++)
    {
        if (l.ids[i] == prop)
        {
            return true;
        }
    }
    return false;
}

/* Property_List leaves out these four (clause 12.1.1.4.1) */
static bool in_property_list(uint16_t prop)
{
    return prop != PROP_OBJECT_IDENTIFIER && prop != PROP_OBJECT_NAME &&
           prop != PROP_OBJECT_TYPE && prop != PROP_PROPERTY_LIST;
}

/* ============================================================ commanding */

/* highest-priority slot in use (0-based), PA_SIZE if none */
static uint8_t pa_top(uint16_t used)
{
    uint8_t p = 0;

    while (p < PA_SIZE && !(used & (1u << p)))
    {
        p++;
    }
    return p;
}

static void bo_apply(uint8_t i)
{
    uint8_t p = pa_top(s_bo[i].used);
    uint8_t v = (p < PA_SIZE) ? s_bo[i].pa[p] : s_bo[i].relinquish;

    if (!s_bo[i].oos)
    {
        io_do_set(i, v == BINARY_ACTIVE);
    }
}

static void ao_apply(uint8_t i)
{
    uint8_t p = pa_top(s_ao[i].used);
    float v = (p < PA_SIZE) ? s_ao[i].pa[p] : s_ao[i].relinquish;

    if (!s_ao[i].oos)
    {
        io_ao_set(i, (uint16_t)(v * 10.0f + 0.5f));
    }
}

static uint32_t ai_units(uint8_t i)
{
    const char *u = g_settings.ai[i].unit;

    if (strcmp(u, "V") == 0)  return UNITS_VOLTS;
    if (strcmp(u, "mA") == 0) return UNITS_MILLIAMPERES;
    if (strcmp(u, "C") == 0)  return UNITS_DEGREES_CELSIUS;
    if (strcmp(u, "%") == 0)  return UNITS_PERCENT;
    return UNITS_NO_UNITS;
}

static float ai_value(uint8_t i)
{
    return s_ai[i].oos ? s_ai[i].pv_oos : (float)io_ai_val(i) / 1000.0f;
}

static uint8_t bi_value(uint8_t i)
{
    if (s_bi[i].oos)
    {
        return s_bi[i].pv_oos;
    }
    return io_di(i) ? BINARY_ACTIVE : BINARY_INACTIVE;
}

/* ================================================================= objects */

void obj_init(void)
{
    memset(s_ai, 0, sizeof(s_ai));
    memset(s_ao, 0, sizeof(s_ao));
    memset(s_bi, 0, sizeof(s_bi));
    memset(s_bo, 0, sizeof(s_bo));

    /* Relinquish_Default = the power-on state, so a BACnet relinquish does
     * not fight the output's own setting */
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        s_bo[i].relinquish = g_settings.dout[i].power_on == DO_PWR_ON ? BINARY_ACTIVE : BINARY_INACTIVE;
    }
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        memcpy(s_ai_name[i], "AI-1", 5);
        s_ai_name[i][3] = (char)('1' + i);
    }
    for (uint8_t i = 0; i < AO_COUNT; i++)
    {
        memcpy(s_ao_name[i], "AO-1", 5);
        s_ao_name[i][3] = (char)('1' + i);
    }
}

uint32_t obj_device_instance(void)
{
    return settings_bacnet_instance();
}

const char *obj_device_name(void)
{
    return g_settings.bac_name;
}

static const struct { uint16_t type; uint8_t count; } s_groups[] =
{
    { OBJ_ANALOG_INPUT,  AI_COUNT },
    { OBJ_ANALOG_OUTPUT, AO_COUNT },
    { OBJ_BINARY_INPUT,  DI_COUNT },
    { OBJ_BINARY_OUTPUT, DO_COUNT },
};

uint16_t obj_count(void)
{
    return (uint16_t)(1u + AI_COUNT + AO_COUNT + DI_COUNT + DO_COUNT);
}

bool obj_at(uint16_t index, uint16_t *type, uint32_t *instance)
{
    if (index == 0)
    {
        *type = OBJ_DEVICE;
        *instance = obj_device_instance();
        return true;
    }
    index--;
    for (uint8_t g = 0; g < sizeof(s_groups) / sizeof(s_groups[0]); g++)
    {
        if (index < s_groups[g].count)
        {
            *type = s_groups[g].type;
            *instance = index + 1u;
            return true;
        }
        index = (uint16_t)(index - s_groups[g].count);
    }
    return false;
}

static uint32_t count_of(uint16_t type)
{
    for (uint8_t g = 0; g < sizeof(s_groups) / sizeof(s_groups[0]); g++)
    {
        if (s_groups[g].type == type)
        {
            return s_groups[g].count;
        }
    }
    return 0;
}

bool obj_exists(uint16_t type, uint32_t instance)
{
    if (type == OBJ_DEVICE)
    {
        return instance == obj_device_instance();
    }
    return instance >= 1u && instance <= count_of(type);
}

const char *obj_name(uint16_t type, uint32_t instance)
{
    uint32_t i = instance - 1u;

    switch (type)
    {
        case OBJ_DEVICE:        return obj_device_name();
        case OBJ_ANALOG_INPUT:  return g_settings.ai[i].name;
        case OBJ_ANALOG_OUTPUT: return s_ao_name[i];
        case OBJ_BINARY_INPUT:  return g_settings.di[i].name;
        case OBJ_BINARY_OUTPUT: return g_settings.dout[i].name;
        default:                return "";
    }
}

bool obj_find_name(const char *name, uint16_t len, uint16_t *type, uint32_t *instance)
{
    for (uint16_t k = 0; k < obj_count(); k++)
    {
        const char *n;

        (void)obj_at(k, type, instance);
        n = obj_name(*type, *instance);
        if (strlen(n) == len && memcmp(n, name, len) == 0)
        {
            return true;
        }
    }
    return false;
}

/* ================================================================== reading */

static bool fail(bac_err_t *e, uint8_t cls, uint8_t code)
{
    e->cls = cls;
    e->code = code;
    return false;
}

/* BACnetARRAY: index 0 = element count, 1..n = one element, ALL = all of them */
typedef void (*elem_fn_t)(bacw_t *w, uint32_t n, uint32_t ctx);

static bool enc_array(bacw_t *w, uint32_t index, uint32_t count, elem_fn_t elem, uint32_t ctx, bac_err_t *e)
{
    if (index == 0)
    {
        enc_unsigned(w, count);
    }
    else if (index == BACNET_ARRAY_ALL)
    {
        for (uint32_t n = 1; n <= count; n++)
        {
            elem(w, n, ctx);
        }
    }
    else if (index <= count)
    {
        elem(w, index, ctx);
    }
    else
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_INVALID_ARRAY_INDEX);
    }
    return true;
}

static void elem_object(bacw_t *w, uint32_t n, uint32_t ctx)
{
    uint16_t type = OBJ_DEVICE;
    uint32_t inst = 0;

    (void)ctx;
    (void)obj_at((uint16_t)(n - 1u), &type, &inst);
    enc_oid(w, type, inst);
}

/* ctx = object type */
static void elem_property(bacw_t *w, uint32_t n, uint32_t ctx)
{
    prop_list_t l = props_of((uint16_t)ctx);

    for (uint8_t i = 0; i < l.n_all; i++)
    {
        if (in_property_list(l.ids[i]) && --n == 0)
        {
            enc_enumerated(w, l.ids[i]);
            return;
        }
    }
}

static uint32_t property_list_count(uint16_t type)
{
    prop_list_t l = props_of(type);
    uint32_t n = 0;

    for (uint8_t i = 0; i < l.n_all; i++)
    {
        n += in_property_list(l.ids[i]) ? 1u : 0u;
    }
    return n;
}

/* ctx = BO index */
static void elem_bo_priority(bacw_t *w, uint32_t n, uint32_t ctx)
{
    if (s_bo[ctx].used & (1u << (n - 1u)))
    {
        enc_enumerated(w, s_bo[ctx].pa[n - 1u]);
    }
    else
    {
        enc_null(w);
    }
}

/* ctx = AO index */
static void elem_ao_priority(bacw_t *w, uint32_t n, uint32_t ctx)
{
    if (s_ao[ctx].used & (1u << (n - 1u)))
    {
        enc_real(w, s_ao[ctx].pa[n - 1u]);
    }
    else
    {
        enc_null(w);
    }
}

static void enc_current_priority(bacw_t *w, uint16_t used)
{
    uint8_t p = pa_top(used);

    if (p < PA_SIZE)
    {
        enc_unsigned(w, p + 1u);
    }
    else
    {
        enc_null(w);    /* running on Relinquish_Default */
    }
}

static void set_bit(uint8_t *bits, uint8_t n)
{
    bits[n / 8u] |= (uint8_t)(0x80u >> (n % 8u));
}

static bool read_device(uint32_t prop, uint32_t index, bacw_t *w, bac_err_t *e)
{
    uint8_t bits[8];

    switch (prop)
    {
        case PROP_SYSTEM_STATUS:            enc_enumerated(w, SYSTEM_STATUS_OPERATIONAL); break;
        case PROP_VENDOR_NAME:              enc_charstr(w, VENDOR_NAME); break;
        case PROP_VENDOR_IDENTIFIER:        enc_unsigned(w, BACNET_VENDOR_ID); break;
        case PROP_MODEL_NAME:               enc_charstr(w, BOARD_MODEL); break;
        case PROP_FIRMWARE_REVISION:        enc_charstr(w, FW_VERSION); break;
        case PROP_APPLICATION_SOFTWARE_VERSION: enc_charstr(w, FW_VERSION); break;
        case PROP_PROTOCOL_VERSION:         enc_unsigned(w, 1); break;
        case PROP_PROTOCOL_REVISION:        enc_unsigned(w, 14); break;
        case PROP_MAX_APDU_LENGTH_ACCEPTED: enc_unsigned(w, BACNET_MAX_APDU); break;
        case PROP_SEGMENTATION_SUPPORTED:   enc_enumerated(w, SEGMENTATION_NONE); break;
        case PROP_APDU_TIMEOUT:             enc_unsigned(w, 3000); break;
        case PROP_NUMBER_OF_APDU_RETRIES:   enc_unsigned(w, 3); break;
        case PROP_DEVICE_ADDRESS_BINDING:   break;      /* empty list: no bindings kept */
        case PROP_DATABASE_REVISION:        enc_unsigned(w, 1); break;
        case PROP_DESCRIPTION:              enc_charstr(w, g_settings.dev_name); break;

        case PROP_PROTOCOL_SERVICES_SUPPORTED:
            memset(bits, 0, sizeof(bits));
            set_bit(bits, SS_READ_PROPERTY);
            set_bit(bits, SS_READ_PROPERTY_MULTIPLE);
            set_bit(bits, SS_WRITE_PROPERTY);
            set_bit(bits, SS_REINITIALIZE_DEVICE);
            set_bit(bits, SS_I_AM);
            set_bit(bits, SS_I_HAVE);
            set_bit(bits, SS_WHO_HAS);
            set_bit(bits, SS_WHO_IS);
            enc_bitstring(w, bits, SS_BIT_COUNT);
            break;

        case PROP_PROTOCOL_OBJECT_TYPES_SUPPORTED:
            memset(bits, 0, sizeof(bits));
            set_bit(bits, OBJ_ANALOG_INPUT);
            set_bit(bits, OBJ_ANALOG_OUTPUT);
            set_bit(bits, OBJ_BINARY_INPUT);
            set_bit(bits, OBJ_BINARY_OUTPUT);
            set_bit(bits, OBJ_DEVICE);
            enc_bitstring(w, bits, OTS_BIT_COUNT);
            break;

        case PROP_OBJECT_LIST:
            return enc_array(w, index, obj_count(), elem_object, 0, e);

        default:
            return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    return true;
}

static bool read_ai(uint8_t i, uint32_t prop, bacw_t *w, bac_err_t *e)
{
    switch (prop)
    {
        case PROP_PRESENT_VALUE: enc_real(w, ai_value(i)); break;
        case PROP_UNITS:         enc_enumerated(w, ai_units(i)); break;
        case PROP_DESCRIPTION:   enc_charstr(w, "scaled value, see the Analog page"); break;
        case PROP_RELIABILITY:   enc_enumerated(w, RELIABILITY_NO_FAULT); break;
        default:                 return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    return true;
}

static bool read_ao(uint8_t i, uint32_t prop, uint32_t index, bacw_t *w, bac_err_t *e)
{
    switch (prop)
    {
        case PROP_PRESENT_VALUE:      enc_real(w, (float)io_ao(i) / 10.0f); break;
        case PROP_UNITS:              enc_enumerated(w, UNITS_PERCENT); break;
        case PROP_RELINQUISH_DEFAULT: enc_real(w, s_ao[i].relinquish); break;
        case PROP_DESCRIPTION:        enc_charstr(w, "PWM analog output 0..100 %"); break;
        case PROP_RELIABILITY:        enc_enumerated(w, RELIABILITY_NO_FAULT); break;
        case PROP_CURRENT_COMMAND_PRIORITY: enc_current_priority(w, s_ao[i].used); break;
        case PROP_PRIORITY_ARRAY:
            return enc_array(w, index, PA_SIZE, elem_ao_priority, i, e);
        default:
            return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    return true;
}

static bool read_bi(uint8_t i, uint32_t prop, bacw_t *w, bac_err_t *e)
{
    switch (prop)
    {
        case PROP_PRESENT_VALUE: enc_enumerated(w, bi_value(i)); break;
        case PROP_POLARITY:      enc_enumerated(w, g_settings.di[i].invert ? POLARITY_REVERSE : POLARITY_NORMAL); break;
        case PROP_DESCRIPTION:   enc_charstr(w, "Digital input"); break;
        case PROP_RELIABILITY:   enc_enumerated(w, RELIABILITY_NO_FAULT); break;
        case PROP_ACTIVE_TEXT:   enc_charstr(w, "On"); break;
        case PROP_INACTIVE_TEXT: enc_charstr(w, "Off"); break;
        default:                 return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    return true;
}

static bool read_bo(uint8_t i, uint32_t prop, uint32_t index, bacw_t *w, bac_err_t *e)
{
    switch (prop)
    {
        case PROP_PRESENT_VALUE:      enc_enumerated(w, io_do(i) ? BINARY_ACTIVE : BINARY_INACTIVE); break;
        case PROP_POLARITY:           enc_enumerated(w, POLARITY_NORMAL); break;
        case PROP_RELINQUISH_DEFAULT: enc_enumerated(w, s_bo[i].relinquish); break;
        case PROP_DESCRIPTION:        enc_charstr(w, "Relay / digital output"); break;
        case PROP_RELIABILITY:        enc_enumerated(w, RELIABILITY_NO_FAULT); break;
        case PROP_ACTIVE_TEXT:        enc_charstr(w, "On"); break;
        case PROP_INACTIVE_TEXT:      enc_charstr(w, "Off"); break;
        case PROP_CURRENT_COMMAND_PRIORITY: enc_current_priority(w, s_bo[i].used); break;
        case PROP_PRIORITY_ARRAY:
            return enc_array(w, index, PA_SIZE, elem_bo_priority, i, e);
        default:
            return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    return true;
}

static bool is_array(uint32_t prop)
{
    return prop == PROP_OBJECT_LIST || prop == PROP_PRIORITY_ARRAY || prop == PROP_PROPERTY_LIST;
}

static bool out_of_service(uint16_t type, uint8_t i)
{
    switch (type)
    {
        case OBJ_ANALOG_INPUT:  return s_ai[i].oos;
        case OBJ_ANALOG_OUTPUT: return s_ao[i].oos;
        case OBJ_BINARY_INPUT:  return s_bi[i].oos;
        case OBJ_BINARY_OUTPUT: return s_bo[i].oos;
        default:                return false;
    }
}

bool obj_read(uint16_t type, uint32_t instance, uint32_t prop, uint32_t index,
              bacw_t *w, bac_err_t *e)
{
    uint8_t i = (uint8_t)(instance - 1u);

    if (!obj_exists(type, instance))
    {
        return fail(e, ERR_CLASS_OBJECT, ERR_CODE_UNKNOWN_OBJECT);
    }
    if (!has_prop(type, prop))
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    if (index != BACNET_ARRAY_ALL && !is_array(prop))
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_PROPERTY_IS_NOT_AN_ARRAY);
    }

    /* properties every object has */
    switch (prop)
    {
        case PROP_OBJECT_IDENTIFIER:
            enc_oid(w, type, instance);
            return true;

        case PROP_OBJECT_NAME:
            enc_charstr(w, obj_name(type, instance));
            return true;

        case PROP_OBJECT_TYPE:
            enc_enumerated(w, type);
            return true;

        case PROP_PROPERTY_LIST:
            return enc_array(w, index, property_list_count(type), elem_property, type, e);

        case PROP_EVENT_STATE:
            enc_enumerated(w, EVENT_STATE_NORMAL);
            return true;

        case PROP_OUT_OF_SERVICE:
            enc_boolean(w, out_of_service(type, i));
            return true;

        case PROP_STATUS_FLAGS:
        {
            /* {in-alarm, fault, overridden, out-of-service} */
            uint8_t flags = out_of_service(type, i) ? 0x10u : 0x00u;
            enc_bitstring(w, &flags, 4);
            return true;
        }

        default:
            break;
    }

    switch (type)
    {
        case OBJ_DEVICE:        return read_device(prop, index, w, e);
        case OBJ_ANALOG_INPUT:  return read_ai(i, prop, w, e);
        case OBJ_ANALOG_OUTPUT: return read_ao(i, prop, index, w, e);
        case OBJ_BINARY_INPUT:  return read_bi(i, prop, w, e);
        case OBJ_BINARY_OUTPUT: return read_bo(i, prop, index, w, e);
        default:                return fail(e, ERR_CLASS_OBJECT, ERR_CODE_UNKNOWN_OBJECT);
    }
}

/* ================================================================== writing */

static bool want_binary(const bacval_t *v, bac_err_t *e)
{
    if (v->type != TAG_ENUMERATED)
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_INVALID_DATA_TYPE);
    }
    if (v->u > BINARY_ACTIVE)
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_VALUE_OUT_OF_RANGE);
    }
    return true;
}

/* REAL 0..100 (Unsigned / Signed taken too: some tools send whole numbers so) */
static bool want_percent(const bacval_t *v, float *out, bac_err_t *e)
{
    float f;

    switch (v->type)
    {
        case TAG_REAL:     f = v->r; break;
        case TAG_UNSIGNED: f = (float)v->u; break;
        case TAG_SIGNED:   f = (float)v->i; break;
        default:           return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_INVALID_DATA_TYPE);
    }
    if (!(f >= 0.0f && f <= 100.0f))       /* also rejects NaN */
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_VALUE_OUT_OF_RANGE);
    }
    *out = f;
    return true;
}

static bool write_bo(uint8_t i, uint32_t prop, const bacval_t *v, uint8_t priority, bac_err_t *e)
{
    uint16_t bit = (uint16_t)(1u << (priority - 1u));

    switch (prop)
    {
        case PROP_PRESENT_VALUE:
            /* commandable: the value goes into its priority slot, Null frees it */
            if (v->type == TAG_NULL)
            {
                s_bo[i].used &= (uint16_t)~bit;
            }
            else if (want_binary(v, e))
            {
                s_bo[i].pa[priority - 1u] = (uint8_t)v->u;
                s_bo[i].used |= bit;
            }
            else
            {
                return false;
            }
            break;

        case PROP_RELINQUISH_DEFAULT:
            if (!want_binary(v, e))
            {
                return false;
            }
            s_bo[i].relinquish = (uint8_t)v->u;
            if (s_bo[i].used)
            {
                return true;        /* a priority is in charge: nothing changes now */
            }
            break;

        case PROP_OUT_OF_SERVICE:
            s_bo[i].oos = v->b;
            return true;            /* leaving out of service does not re-drive the output */

        default:
            return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_WRITE_ACCESS_DENIED);
    }
    bo_apply(i);
    return true;
}

static bool write_ao(uint8_t i, uint32_t prop, const bacval_t *v, uint8_t priority, bac_err_t *e)
{
    uint16_t bit = (uint16_t)(1u << (priority - 1u));
    float f;

    switch (prop)
    {
        case PROP_PRESENT_VALUE:
            if (v->type == TAG_NULL)
            {
                s_ao[i].used &= (uint16_t)~bit;
            }
            else if (want_percent(v, &f, e))
            {
                s_ao[i].pa[priority - 1u] = f;
                s_ao[i].used |= bit;
            }
            else
            {
                return false;
            }
            break;

        case PROP_RELINQUISH_DEFAULT:
            if (!want_percent(v, &f, e))
            {
                return false;
            }
            s_ao[i].relinquish = f;
            if (s_ao[i].used)
            {
                return true;
            }
            break;

        case PROP_OUT_OF_SERVICE:
            s_ao[i].oos = v->b;
            return true;

        default:
            return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_WRITE_ACCESS_DENIED);
    }
    ao_apply(i);
    return true;
}

bool obj_write(uint16_t type, uint32_t instance, uint32_t prop, uint32_t index,
               const bacval_t *v, uint8_t priority, bac_err_t *e)
{
    uint8_t i = (uint8_t)(instance - 1u);

    if (!obj_exists(type, instance))
    {
        return fail(e, ERR_CLASS_OBJECT, ERR_CODE_UNKNOWN_OBJECT);
    }
    if (!has_prop(type, prop))
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_UNKNOWN_PROPERTY);
    }
    if (index != BACNET_ARRAY_ALL)
    {
        return fail(e, ERR_CLASS_PROPERTY,
                    is_array(prop) ? ERR_CODE_WRITE_ACCESS_DENIED : ERR_CODE_PROPERTY_IS_NOT_AN_ARRAY);
    }
    if (prop == PROP_OUT_OF_SERVICE && v->type != TAG_BOOLEAN)
    {
        return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_INVALID_DATA_TYPE);
    }

    switch (type)
    {
        case OBJ_ANALOG_INPUT:
            if (prop == PROP_OUT_OF_SERVICE)
            {
                if (v->b && !s_ai[i].oos)
                {
                    s_ai[i].pv_oos = (float)io_ai_val(i) / 1000.0f;   /* starts from the live value */
                }
                s_ai[i].oos = v->b;
                return true;
            }
            if (prop == PROP_PRESENT_VALUE)
            {
                /* an input's value is only writable while it is out of service */
                if (!s_ai[i].oos)
                {
                    return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_WRITE_ACCESS_DENIED);
                }
                if (v->type != TAG_REAL)
                {
                    return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_INVALID_DATA_TYPE);
                }
                s_ai[i].pv_oos = v->r;
                return true;
            }
            break;

        case OBJ_BINARY_INPUT:
            if (prop == PROP_OUT_OF_SERVICE)
            {
                if (v->b && !s_bi[i].oos)
                {
                    s_bi[i].pv_oos = bi_value(i);
                }
                s_bi[i].oos = v->b;
                return true;
            }
            if (prop == PROP_PRESENT_VALUE)
            {
                if (!s_bi[i].oos)
                {
                    return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_WRITE_ACCESS_DENIED);
                }
                if (!want_binary(v, e))
                {
                    return false;
                }
                s_bi[i].pv_oos = (uint8_t)v->u;
                return true;
            }
            break;

        case OBJ_ANALOG_OUTPUT:
            return write_ao(i, prop, v, priority, e);

        case OBJ_BINARY_OUTPUT:
            return write_bo(i, prop, v, priority, e);

        default:
            break;
    }
    return fail(e, ERR_CLASS_PROPERTY, ERR_CODE_WRITE_ACCESS_DENIED);
}
