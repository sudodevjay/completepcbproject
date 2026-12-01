/**
  ******************************************************************************
  * @file    bacnet_obj.h
  * @brief   The BACnet objects of this controller: the Device object and one
  *          object per I/O channel (io.h). Instances start at 1.
  *
  *   Device    <instance>   name from the web page (Protocol -> UDP Server)
  *   AI 1..4   analog inputs, raw 0..4095 (0..3.3 V at the pin), read only
  *   AO 1..4   analog outputs, 0..100 %, commandable (priority array)
  *   BI 1..8   digital inputs (after the per-input invert), names from the web page
  *   BO 1..4   outputs / relays, commandable (priority array), names from the web page
  *
  * Present_Value of AO / BO shows the real output, so a change made by another
  * protocol (web page, TCP, Modbus, MQTT, an input action) is seen here too.
  * A BACnet write drives the output at once; relinquishing every priority
  * puts the output to Relinquish_Default (= its power-on state).
  *
  * Every object answers Out_Of_Service (writable): an AI or BI that is out of
  * service takes Present_Value writes (testing a head-end without the real
  * signal), an AO / BO that is out of service stops driving its output.
  ******************************************************************************
  */
#ifndef __BACNET_OBJ_H
#define __BACNET_OBJ_H

#include "main.h"
#include "bacnet_enc.h"

typedef struct
{
    uint8_t cls;            /* ERR_CLASS_xxx */
    uint8_t code;           /* ERR_CODE_xxx */
} bac_err_t;

/* empty priority arrays; call after settings_load() and io_init() */
void obj_init(void);

uint32_t    obj_device_instance(void);
const char *obj_device_name(void);

/* all objects including the Device; index 0 is the Device */
uint16_t obj_count(void);
bool     obj_at(uint16_t index, uint16_t *type, uint32_t *instance);
bool     obj_exists(uint16_t type, uint32_t instance);

/* Object_Name lookup (Who-Has) */
const char *obj_name(uint16_t type, uint32_t instance);
bool obj_find_name(const char *name, uint16_t len, uint16_t *type, uint32_t *instance);

/* the property ids behind PROP_ALL / PROP_REQUIRED / PROP_OPTIONAL (ReadPropertyMultiple) */
const uint16_t *obj_prop_list(uint16_t type, uint32_t which, uint8_t *count);

/* Encodes the value(s) of one property into w. index = BACNET_ARRAY_ALL for
 * the whole property. False -> e says why. */
bool obj_read(uint16_t type, uint32_t instance, uint32_t prop, uint32_t index,
              bacw_t *w, bac_err_t *e);

/* priority 1..16 (commandable objects only use it) */
bool obj_write(uint16_t type, uint32_t instance, uint32_t prop, uint32_t index,
               const bacval_t *v, uint8_t priority, bac_err_t *e);

#endif /* __BACNET_OBJ_H */
