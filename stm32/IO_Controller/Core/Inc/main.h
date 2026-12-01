/**
  ******************************************************************************
  * @file    main.h
  * @brief   Network I/O controller - pin map, I/O counts and factory defaults.
  *          Pure CMSIS (no HAL), STM32F401RET6 + W5500.
  *          Board: same PCB as BarrierController / QR_Scanner_Houston.
  *
  * Pin map (LQFP64). "board" = already wired on the PCB, "new" = chosen for
  * this project (free pins on the PCB, wire them on the next revision):
  *
  *   Function          Pin    Peripheral        Source
  *   ----------------  -----  ----------------  -------
  *   DO1 relay R1      PA12   GPIO out          board
  *   DO2 relay R2      PA11   GPIO out          board
  *   DO3               PB8    GPIO out          new
  *   DO4               PB9    GPIO out          new
  *   DI1               PA1    GPIO in, pull-up  board
  *   DI2..DI5          PB12..PB15               new
  *   DI6..DI8          PC10, PC11, PC12         new
  *   AI1..AI4          PC0..PC3  ADC1_IN10..13  new   (0..3.3 V at the pin)
  *   AO1..AO4          PA6, PA7, PB0, PB1       new   (TIM3 CH1..4 PWM 10 kHz,
  *                                                     RC filter + op-amp -> 0..10 V)
  *   RS485 TX / RX     PC6 / PC7  USART6        board
  *   RS485 DE+/RE      PC8    GPIO out          new
  *   W5500 SCK/MISO/   PB3/PB4/ SPI1            board
  *         MOSI/CS     PB5/PB6
  *   EEPROM SDA / SCL  PC9 / PA8  I2C3          board (AT24C128 + 24AA02E48)
  *   Status LED        PD2    GPIO out          board
  *   SWD               PA13 / PA14              board
  *   Free              PA0, PA2..PA5, PA9, PA10, PA15, PB2, PB7, PB10, PC4, PC5, PC13
  ******************************************************************************
  */
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f4xx.h"
#include <stdint.h>
#include <stdbool.h>

/* ---------------------------------------------------------------- identity */
#define BOARD_MODEL          "HS-NIO-8"
#define FW_VERSION           "1.0.0"
#define VENDOR_NAME          "Houston Systems"
#define BACNET_VENDOR_ID     260u           /* unregistered / test vendor id */

/* ------------------------------------------------------------------ counts */
#define DI_COUNT             8u
#define DO_COUNT             4u
#define AI_COUNT             4u
#define AO_COUNT             4u

/* Pins are bit masks (1 << n) so they go straight into BSRR / IDR. */

/* W5500 chip select (spi1.c sets up SCK/MISO/MOSI itself) */
#define W5500_CS_Pin         (1u << 6)      /* PB6 */
#define W5500_CS_GPIO_Port   GPIOB

/* Status LED: 1 Hz = running, 4 Hz = W5500 not answering, steady = cable out */
#define LED_Pin              (1u << 2)      /* PD2 */
#define LED_GPIO_Port        GPIOD

/* RS485 driver enable (high = transmit) */
#define RS485_DE_Pin         (1u << 8)      /* PC8 */
#define RS485_DE_GPIO_Port   GPIOC

#define RELAY_ACTIVE_HIGH    1              /* outputs: 1 = pin high switches on */
#define DI_ACTIVE_LOW        1              /* inputs: optocoupler pulls the pin low */

/* I2C3: AT24C128 settings EEPROM + 24AA02E48 (see eeprom.c) */
#define MAC_CHIP_I2C_ADDR    0x50

/* -------------------------------------------------------- factory defaults */
#define CFG_MAC_ADDR         {0x00, 0x08, 0xDC, 0x4E, 0x49, 0x01}
#define CFG_IP_ADDR          {192, 168, 1, 200}
#define CFG_SUBNET_MASK      {255, 255, 255, 0}
#define CFG_GATEWAY          {192, 168, 1, 1}
#define CFG_DEVICE_NAME      "HS-NIO-8"
#define CFG_WEB_USER         "admin"
#define CFG_WEB_PASSWORD     "Housys@123"
#define CFG_HTTP_PORT        80u

/* Pin and UART writes used by io.c / rs485.c. On the board these are the
 * plain register writes; the PC simulator (sim/, -DSIM_HOST) sees them. */
#ifdef SIM_HOST
void sim_bsrr(GPIO_TypeDef *port, uint32_t v);
void sim_uart6_put(uint8_t b);
#define GPIO_BSRR_WRITE(port, v)  sim_bsrr((port), (v))
#define USART6_PUT(b)             sim_uart6_put(b)
#else
#define GPIO_BSRR_WRITE(port, v)  ((port)->BSRR = (v))
#define USART6_PUT(b)             (USART6->DR = (b))
#endif

/* milliseconds since start-up (SysTick) */
uint32_t millis(void);

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
