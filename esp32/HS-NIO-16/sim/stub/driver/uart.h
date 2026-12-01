/* PC simulator: UART1 = the RS485 line on TCP 127.0.0.1:15485 (sim_hw.c) */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#define pdMS_TO_TICKS(ms) (ms)
#define UART_NUM_1 1
#define UART_PIN_NO_CHANGE (-1)
typedef int uart_port_t;
typedef enum { UART_DATA_8_BITS = 3 } uart_word_length_t;
typedef enum { UART_PARITY_DISABLE = 0, UART_PARITY_EVEN = 2, UART_PARITY_ODD = 3 } uart_parity_t;
typedef enum { UART_STOP_BITS_1 = 1, UART_STOP_BITS_2 = 3 } uart_stop_bits_t;
typedef enum { UART_HW_FLOWCTRL_DISABLE = 0 } uart_hw_flowcontrol_t;
typedef enum { UART_SCLK_DEFAULT = 0 } uart_sclk_t;
typedef struct { int baud_rate; uart_word_length_t data_bits; uart_parity_t parity; uart_stop_bits_t stop_bits;
                 uart_hw_flowcontrol_t flow_ctrl; uart_sclk_t source_clk; } uart_config_t;
esp_err_t uart_driver_install(uart_port_t p, int rx, int tx, int qsize, void *q, int flags);
esp_err_t uart_param_config(uart_port_t p, const uart_config_t *c);
esp_err_t uart_set_pin(uart_port_t p, int tx, int rx, int rts, int cts);
esp_err_t uart_set_rx_timeout(uart_port_t p, uint8_t t);
int uart_write_bytes(uart_port_t p, const void *src, size_t n);
esp_err_t uart_wait_tx_done(uart_port_t p, int ticks);
esp_err_t uart_get_buffered_data_len(uart_port_t p, size_t *n);
int uart_read_bytes(uart_port_t p, void *buf, uint32_t n, int ticks);
