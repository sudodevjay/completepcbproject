/**
  ******************************************************************************
  * @file    rs485.h
  * @brief   RS485 on UART1 (TX GPIO16, RX GPIO17). The A16 v3 uses a
  *          MAX13487 with automatic direction, so there is no DE pin.
  *          Protocol from the web page:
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
