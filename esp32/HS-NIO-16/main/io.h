/**
  ******************************************************************************
  * @file    io.h
  * @brief   KC868-A16 v3: 16 digital inputs and 16 outputs on four PCF8574
  *          I2C expanders, 4 analog inputs on the ESP32-S3 ADC1. No analog
  *          outputs (AO_COUNT 0; the io_ao calls stay for the shared code).
  *          Channels are 0-based here; the protocols and the web page number
  *          them from 1.
  ******************************************************************************
  */
#ifndef __IO_H
#define __IO_H

#include "main.h"

#define AI_MAX_RAW      4095u
#define AO_MAX          1000u           /* analog outputs in 0.1 % steps */

/* event bits from io_take_events() */
#define EV_DI(n)        (1ul << (n))
#define EV_DO(n)        (1ul << (16u + (n)))
#define EV_DI_ANY       0x0000FFFFul
#define EV_DO_ANY       0xFFFF0000ul

void     io_init(void);             /* after settings_load(): outputs to power-on state */
void     io_poll(void);             /* every main loop pass */

bool     io_di(uint8_t n);          /* debounced, after the per-input invert */
uint32_t io_di_mask(void);

bool     io_do(uint8_t n);
uint32_t io_do_mask(void);
void     io_do_set(uint8_t n, bool on);
void     io_do_toggle(uint8_t n);
void     io_do_pulse(uint8_t n, uint16_t ms);
void     io_do_all(bool on);

uint16_t io_ai(uint8_t n);          /* raw 0..4095 */
uint16_t io_ai_mv(uint8_t n);       /* millivolts at the pin (calibrated) */
uint32_t io_ai_val(uint8_t n);      /* scaled value in milli-units (settings ai[n]) */

bool     io_ok(void);               /* all four expanders answer */

uint16_t io_ao(uint8_t n);          /* 0..AO_MAX */
void     io_ao_set(uint8_t n, uint16_t v);

/* changes since the last call (EV_DI / EV_DO bits) */
uint32_t io_take_events(void);

#endif /* __IO_H */
