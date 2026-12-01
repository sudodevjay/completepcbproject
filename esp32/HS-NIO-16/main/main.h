/**
  ******************************************************************************
  * @file    main.h
  * @brief   HS-NIO-16 network I/O controller on the KinCony KC868-A16 v3
  *          (ESP32-S3-WROOM-1U N16R8, ESP-IDF v6). Pin map, I/O counts,
  *          factory defaults.
  *
  * The protocol code (http, net, cmd, modbus, mqtt, bacnet, settings, util)
  * is the same as the STM32 IO_Controller; only the hardware layer is new:
  *   sock.c    lwIP sockets behind the old w5500.h socket API
  *   io.c      PCF8574 expanders + ESP32-S3 ADC
  *   rs485.c   UART1
  *   eeprom.c  settings in NVS flash
  *
  * KC868-A16 v3 pin map (KinCony forum tid=7614 / ESPHome device page):
  *
  *   Function           GPIO / address
  *   -----------------  -----------------------------------------------
  *   I2C bus            SDA 9, SCL 10 (400 kHz)
  *   DI 1..8            PCF8574 0x21, P0..P7 (optocoupler, low = active)
  *   DI 9..16           PCF8574 0x22, P0..P7
  *   DO 1..8            PCF8574 0x24, P0..P7 (low = output on)
  *   DO 9..16           PCF8574 0x25, P0..P7
  *   AI 1..4            GPIO 4, 6, 7, 5  (ADC1 ch 3, 5, 6, 4), 0..5 V terminal
  *   W5500              SCLK 42, MOSI 43, MISO 44, CS 15, INT 2, RST 1
  *   RS485 (MAX13487)   TX 16, RX 17, automatic direction (no DE pin)
  *   1-Wire             GPIO 47, 48, 38 (pull-ups on the PCB)  - not used yet
  *   Free GPIO          39, 40, 41                             - not used yet
  *   433 MHz RX / TX    GPIO 8 / 18                            - not used yet
  *   Other I2C          24C02 0x50, DS3231 RTC 0x68, SSD1306 0x3C - not used yet
  *   SD card            CS 11, MOSI 12, SCK 13, MISO 14, CD 21  - not used yet
  ******************************************************************************
  */
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "esp_timer.h"
#include "esp_system.h"

/* ---------------------------------------------------------------- identity */
#define BOARD_MODEL          "HS-NIO-16"
#define FW_VERSION           "2.0.0"
#define VENDOR_NAME          "Houston Systems"
#define BACNET_VENDOR_ID     260u           /* unregistered / test vendor id */

/* ------------------------------------------------------------------ counts */
#define DI_COUNT             16u
#define DO_COUNT             16u
#define AI_COUNT             4u
#define AO_COUNT             0u             /* the A16 v3 has no analog outputs */

/* -------------------------------------------------------------------- pins */
#define PIN_I2C_SDA          9
#define PIN_I2C_SCL          10
#define I2C_FREQ_HZ          400000u

#define PCF_DI_LO            0x21           /* DI 1..8  */
#define PCF_DI_HI            0x22           /* DI 9..16 */
#define PCF_DO_LO            0x24           /* DO 1..8  */
#define PCF_DO_HI            0x25           /* DO 9..16 */

#define PIN_ETH_SCLK         42
#define PIN_ETH_MOSI         43
#define PIN_ETH_MISO         44
#define PIN_ETH_CS           15
#define PIN_ETH_INT          2
#define PIN_ETH_RST          1
#define ETH_SPI_MHZ          20

#define PIN_RS485_TX         16
#define PIN_RS485_RX         17

/* AI 1..4 -> GPIO 4, 6, 7, 5 = ADC1 channel 3, 5, 6, 4 */
#define AI_ADC_CHANNELS      { 3, 5, 6, 4 }

#define DO_ACTIVE_LOW        1              /* PCF8574 bit 0 switches the output on */
#define DI_ACTIVE_LOW        1              /* optocoupler pulls the bit low */

/* -------------------------------------------------------- factory defaults */
/* MAC: all zero = use the ESP32's own Ethernet MAC from eFuse */
#define CFG_MAC_ADDR         {0, 0, 0, 0, 0, 0}
#define CFG_IP_ADDR          {192, 168, 1, 200}
#define CFG_SUBNET_MASK      {255, 255, 255, 0}
#define CFG_GATEWAY          {192, 168, 1, 1}
#define CFG_DEVICE_NAME      "HS-NIO-16"
#define CFG_WEB_USER         "admin"
#define CFG_WEB_PASSWORD     "Housys@123"
#define CFG_HTTP_PORT        80u

/* milliseconds since start-up */
static inline uint32_t millis(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* the STM32 code restarts with NVIC_SystemReset() */
#define NVIC_SystemReset()   esp_restart()

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
