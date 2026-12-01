/**
  ******************************************************************************
  * @file    modbus.h
  * @brief   Modbus slave, shared by Modbus TCP (port 502) and Modbus RTU
  *          (RS485). Addresses start at 0:
  *
  *   Coils             0..3   DO1..DO4       FC 01 read, 05 write, 15 write many
  *   Discrete inputs   0..7   DI1..DI8       FC 02
  *   Input registers   0..3   AI1..AI4 raw 0..4095            FC 04
  *                     4..7   AI1..AI4 millivolts at the pin
  *   Holding registers 0..3   AO1..AO4 0..1000 (0.1 %)        FC 03, 06, 16
  ******************************************************************************
  */
#ifndef __MODBUS_H
#define __MODBUS_H

#include "main.h"

/* pdu = [function][data...], len bytes. The answer is written over it;
 * returns the answer length (exception answers included). */
uint16_t modbus_pdu(uint8_t *pdu, uint16_t len, uint16_t max);

/* Modbus TCP server; call every loop pass while the link is up */
void modbus_tcp_poll(void);

uint16_t modbus_crc(const uint8_t *p, uint16_t len);

#endif /* __MODBUS_H */
