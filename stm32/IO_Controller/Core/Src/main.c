/**
  ******************************************************************************
  * @file    main.c
  * @brief   Network I/O controller: 8 DI, 4 DO, 4 AI, 4 AO on a W5500, set up
  *          from a web page. Pure CMSIS, register level (RM0368).
  *
  *   Web page      http://<ip>/  (admin / Housys@123)       http.c, web/index.html
  *   String        TCP server / client, UDP server / client  cmd.c, net.c
  *   HTTP URL API  /cmd?s=<secret>&c=DO1=1                    http.c
  *   MQTT          state + command topics                    mqtt.c
  *   Modbus TCP    port 502                                  modbus.c
  *   BACnet/IP     UDP server protocol, port 47808           bacnet.c, bacnet_obj.c
  *   RS485         Modbus-RTU slave or String                rs485.c
  *   Pin map       main.h
  ******************************************************************************
  */
#include "main.h"
#include "spi1.h"
#include "w5500.h"
#include "i2c3.h"
#include "eeprom.h"
#include "settings.h"
#include "io.h"
#include "net.h"
#include "rs485.h"
#include "bacnet.h"

static volatile uint32_t s_ms;
static bool              s_net_ready;

/* ======================================================================= clock */

/* HSI 16 MHz -> PLL -> SYSCLK 80 MHz (RM0368 ch. 6)
 *   f_VCO  = 16 MHz / PLLM(16) * PLLN(160) = 160 MHz
 *   SYSCLK = f_VCO / PLLP(2)               =  80 MHz
 *   AHB /1 = 80 MHz, APB1 /2 = 40 MHz (max 42; I2C3, TIM3 x2 = 80 MHz),
 *   APB2 /1 = 80 MHz (SPI1, USART6, ADC) */
static void clock_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR = (PWR->CR & ~PWR_CR_VOS) | PWR_CR_VOS_1;   /* scale 2: up to 84 MHz */

    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY))
    {
    }

    RCC->CR &= ~RCC_CR_PLLON;
    while (RCC->CR & RCC_CR_PLLRDY)
    {
    }
    RCC->PLLCFGR = (16u  << RCC_PLLCFGR_PLLM_Pos)
                 | (160u << RCC_PLLCFGR_PLLN_Pos)
                 | (0u   << RCC_PLLCFGR_PLLP_Pos)       /* 00 = /2 */
                 | (4u   << RCC_PLLCFGR_PLLQ_Pos)
                 | RCC_PLLCFGR_PLLSRC_HSI;
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY))
    {
    }

    FLASH->ACR = FLASH_ACR_LATENCY_2WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
    while ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_2WS)
    {
    }

    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2))
              | RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_PPRE2_DIV1;
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL)
    {
    }

    SystemCoreClockUpdate();                            /* -> 80000000 */
    SysTick_Config(SystemCoreClock / 1000u);            /* 1 ms tick */
}

void SysTick_Handler(void)
{
    s_ms++;
}

uint32_t millis(void)
{
    return s_ms;
}

/* ========================================================================= LED */

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_GPIOBEN;
    (void)RCC->AHB1ENR;

    LED_GPIO_Port->BSRR = (uint32_t)LED_Pin << 16;
    LED_GPIO_Port->MODER = (LED_GPIO_Port->MODER & ~(3u << 4)) | (1u << 4);       /* PD2 out */

    /* W5500 CS idle high before SPI starts */
    W5500_CS_GPIO_Port->BSRR = W5500_CS_Pin;
    W5500_CS_GPIO_Port->MODER = (W5500_CS_GPIO_Port->MODER & ~(3u << 12)) | (1u << 12);  /* PB6 out */
}

static void led_poll(bool link)
{
    static uint32_t last;
    uint32_t period;

    if (!s_net_ready)
    {
        period = 125;                       /* 4 Hz: W5500 not answering */
    }
    else if (!link)
    {
        LED_GPIO_Port->BSRR = LED_Pin;      /* steady: cable out */
        return;
    }
    else
    {
        period = 500;                       /* 1 Hz: running */
    }

    if ((millis() - last) >= period)
    {
        last = millis();
        LED_GPIO_Port->ODR ^= LED_Pin;
    }
}

/* ======================================================================== main */

int main(void)
{
    bool link = false, link_was = false;
    uint32_t retry_at = 0;

    clock_init();
    led_init();
    spi1_init();
    i2c3_init();
    (void)eeprom_init();        /* no EEPROM: runs on the defaults, web page says so */
    (void)settings_load();      /* blank / corrupt EEPROM: factory defaults */
    io_init();                  /* outputs to their power-on state */
    rs485_init();
    bacnet_init();
    s_net_ready = net_init();

    for (;;)
    {
        uint32_t ev;

        io_poll();
        rs485_poll();

        if (!s_net_ready)
        {
            /* W5500 did not answer (power-up, loose module): retry every 2 s */
            if ((millis() - retry_at) >= 2000u)
            {
                retry_at = millis();
                s_net_ready = net_init();
            }
        }
        else
        {
            link = w5500_link_up();
            if (link && !link_was)
            {
                net_link_up();
            }
            else if (!link && link_was)
            {
                net_link_down();    /* cable pulled: the peers are gone */
            }
            link_was = link;
            if (link)
            {
                net_poll();
            }
        }

        ev = io_take_events();
        if (ev)
        {
            rs485_events(ev);
            if (link)
            {
                net_events(ev);
            }
        }

        led_poll(link);
    }
}
