/* PC simulator: stands in for CMSIS core_cm4.h. Only what the firmware uses;
 * the core peripherals are plain structs the simulator updates. */
#ifndef SIM_CORE_CM4_H
#define SIM_CORE_CM4_H

#include <stdint.h>

#define __I     volatile const
#define __O     volatile
#define __IO    volatile
#define __IM    volatile const
#define __OM    volatile
#define __IOM   volatile
#define __STATIC_INLINE static inline

typedef struct { volatile uint32_t CTRL, CYCCNT; } DWT_Type;
typedef struct { volatile uint32_t DHCSR, DCRSR, DCRDR, DEMCR; } CoreDebug_Type;

extern DWT_Type       sim_dwt;
extern CoreDebug_Type sim_coredebug;

#define DWT         (&sim_dwt)
#define CoreDebug   (&sim_coredebug)
#define DWT_CTRL_CYCCNTENA_Msk      (1UL)
#define CoreDebug_DEMCR_TRCENA_Msk  (1UL << 24)

void     NVIC_SetPriority(IRQn_Type irq, uint32_t prio);
void     NVIC_EnableIRQ(IRQn_Type irq);
void     NVIC_SystemReset(void);
uint32_t SysTick_Config(uint32_t ticks);

#endif
