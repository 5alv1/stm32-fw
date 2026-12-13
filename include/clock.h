/* clock.h - bring the clock tree to the configuration chosen in config.h.
 *
 * The frequencies are compile-time constants defined by chip/<fam>/chip.h:
 *   SYSCLK_HZ  HCLK_HZ  APB1_HZ  APB2_HZ  APB1_TIM_HZ  APB2_TIM_HZ
 * so code can use them directly (baud rates, SysTick reload, timer setup).
 */
#ifndef FW_CLOCK_H
#define FW_CLOCK_H

#include "fw.h"

void clock_init(void);

#endif
