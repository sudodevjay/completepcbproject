/**
  ******************************************************************************
  * @file    mqtt.h
  * @brief   MQTT 3.1.1 client (QoS 0 publish, QoS 0/1 receive) on W5500 socket 6.
  *
  *   broker      IP address + port from the settings (no DNS)
  *   command     messages on mqtt_cmd are String commands (cmd.h), e.g. "DO1=1"
  *   state       mqtt_state gets {"di":[..],"do":[..],"ai":[..],"ao":[..]}
  *               (retained) after connect, every change, every command and
  *               every 60 s
  ******************************************************************************
  */
#ifndef __MQTT_H
#define __MQTT_H

#include "main.h"

void mqtt_poll(void);
void mqtt_reset(void);
void mqtt_events(uint32_t ev);
const char *mqtt_state(void);   /* for the web page */

#endif /* __MQTT_H */
