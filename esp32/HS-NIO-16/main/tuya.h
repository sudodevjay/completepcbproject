/**
  ******************************************************************************
  * @file    tuya.h
  * @brief   Tuya cloud (Smart Life / Tuya Smart app) over TuyaLink, the way
  *          KinCony's KCS firmware does it: MQTT 3.1.1 over TLS to the Tuya
  *          data centre of the chosen region, licence from the web page
  *          (Product ID, Device ID, Device Secret).
  *
  *   Broker      m1.tuya<region>.com:8883, CA Go Daddy Root G2
  *   Login       client  tuyalink_<deviceId>
  *               user    <deviceId>|signMethod=hmacSha256,timestamp=<s>,secureMode=1,accessType=1
  *               pass    hex HMAC-SHA256(secret, "deviceId=<id>,timestamp=<s>,secureMode=1,accessType=1")
  *   Topics      tylink/<deviceId>/thing/property/report | set | set_response
  *               tylink/<deviceId>/channel/rpc/request | response  (binding QR code)
  *
  * Data model (create these properties on the Tuya IoT platform, TuyaLink product):
  *   switch_1 .. switch_16   bool, read/write   DO1..DO16
  *   input_1  .. input_16    bool, read only    DI1..DI16
  *   analog_1 .. analog_4    value, read only   AI value x100 (set scale 2 on the platform)
  *
  * The MQTT client runs in its own esp-mqtt task; received messages are
  * queued and handled in tuya_poll() on the main loop, like everything
  * else that touches the I/O.
  ******************************************************************************
  */
#ifndef __TUYA_H
#define __TUYA_H

#include "main.h"
#include "util.h"

#define TUYA_REGION_CN      0u
#define TUYA_REGION_US_W    1u
#define TUYA_REGION_US_E    2u
#define TUYA_REGION_EU_C    3u
#define TUYA_REGION_EU_W    4u
#define TUYA_REGION_IN      5u
#define TUYA_REGION_SG      6u
#define TUYA_REGION_MAX     6u

void tuya_init(void);               /* after settings_load() */
void tuya_link_up(void);            /* starts SNTP, connects once time is known */
void tuya_poll(void);               /* every main loop pass */
void tuya_events(uint32_t ev);      /* EV_DI / EV_DO bits -> property report */

const char *tuya_state(void);       /* for the web page */
bool tuya_time_ok(void);            /* SNTP has set the clock */

/* the binding link from Tuya (empty until it arrives) */
const char *tuya_bind_url(void);

/* QR code of the binding link as SVG; false if there is none yet */
bool tuya_bind_svg(sb_t *out);

#endif /* __TUYA_H */
