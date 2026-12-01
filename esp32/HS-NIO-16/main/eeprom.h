/**
  ******************************************************************************
  * @file    eeprom.h
  * @brief   Settings storage. On the STM32 this was the AT24C128; on the
  *          ESP32-S3 the settings block is one NVS blob in flash (the 24C02
  *          on the A16 v3 holds only 256 bytes). Same API, so settings.c is
  *          unchanged: address 0 = the start of the settings blob.
  ******************************************************************************
  */
#ifndef __EEPROM_H
#define __EEPROM_H

#include "main.h"

/* NVS start; false if the flash partition cannot be used */
bool eeprom_init(void);

/* "NVS flash" or "none", for the web page */
const char *eeprom_name(void);

bool eeprom_read(uint16_t mem, void *buf, uint16_t len);
bool eeprom_write(uint16_t mem, const void *buf, uint16_t len);

/* output states for the "Last" power-on setting, a separate small NVS entry
 * (so the settings blob is not rewritten on every relay change) */
bool eeprom_state_read(uint32_t *mask);
bool eeprom_state_write(uint32_t mask);

#endif /* __EEPROM_H */
