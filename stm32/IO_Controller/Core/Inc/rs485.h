/**
  ******************************************************************************
  * @file    rs485.h
  * @brief   RS485 on USART6 (TX PC6, RX PC7, driver enable PC8), interrupt
  *          receive into a ring buffer. Protocol from the web page:
  *            String      - cmd.h commands, one per line, answers + events
  *            Modbus-RTU  - slave at rs_addr, register map in modbus.h
  ******************************************************************************
  */
#ifndef __RS485_H
#define __RS485_H

#include "main.h"

void rs485_init(void);                  /* after settings_load(); no-op when disabled */
void rs485_poll(void);
void rs485_events(uint32_t ev);         /* String mode: DIn=x / DOn=x lines */

#endif /* __RS485_H */
