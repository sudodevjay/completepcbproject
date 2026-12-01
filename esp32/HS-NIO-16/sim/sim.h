/* PC simulator: shared state between sim_main.c and sim_hw.c */
#pragma once
#include <winsock2.h>
#include <stdint.h>

extern uint16_t sim_di;             /* bit n = DI n+1 active */
extern uint16_t sim_ai[4];          /* raw 0..4095 */
extern uint8_t  sim_pcf_out[2];     /* output expander bytes 0x24 / 0x25 */
extern int      sim_i2c_fail;
extern SOCKET   sim_rs;             /* RS485 line client */
extern unsigned long sim_rs_baud;

void sim_uart_rx(const uint8_t *p, int n);
