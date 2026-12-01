/* PC simulator: the real STM32F401 register definitions, with every
 * peripheral the firmware touches redirected to RAM (sim_p) so the firmware
 * code runs unchanged on the PC. */
#ifndef SIM_STM32F4XX_H
#define SIM_STM32F4XX_H

#include "stm32f401xe.h"    /* real header; its core_cm4.h is sim/core_cm4.h */

typedef struct
{
    GPIO_TypeDef       gpioa, gpiob, gpioc, gpiod;
    RCC_TypeDef        rcc;
    ADC_TypeDef        adc1;
    ADC_Common_TypeDef adc_common;
    TIM_TypeDef        tim3;
    USART_TypeDef      usart6;
    FLASH_TypeDef      flash;
    PWR_TypeDef        pwr;
} sim_periph_t;

extern sim_periph_t sim_p;

#undef GPIOA
#undef GPIOB
#undef GPIOC
#undef GPIOD
#undef RCC
#undef ADC1
#undef ADC1_COMMON
#undef ADC
#undef TIM3
#undef USART6
#undef FLASH
#undef PWR

#define GPIOA       (&sim_p.gpioa)
#define GPIOB       (&sim_p.gpiob)
#define GPIOC       (&sim_p.gpioc)
#define GPIOD       (&sim_p.gpiod)
#define RCC         (&sim_p.rcc)
#define ADC1        (&sim_p.adc1)
#define ADC1_COMMON (&sim_p.adc_common)
#define ADC         ADC1_COMMON
#define TIM3        (&sim_p.tim3)
#define USART6      (&sim_p.usart6)
#define FLASH       (&sim_p.flash)
#define PWR         (&sim_p.pwr)

#endif
