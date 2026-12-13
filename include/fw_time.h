/* fw_time.h - SysTick millisecond tick. Each TrustZone world has its own. */
#ifndef FW_TIME_H
#define FW_TIME_H

#include "fw.h"

#ifndef CFG_TICK_HZ
#define CFG_TICK_HZ 1000u
#endif

void time_init(void);
uint32_t millis(void);
void delay_ms(uint32_t ms);

#endif
