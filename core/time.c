#include "fw_time.h"

#ifndef CFG_IRQ_PRIO_SYSTICK
#define CFG_IRQ_PRIO_SYSTICK ((1u << __NVIC_PRIO_BITS) - 1u) /* lowest */
#endif

/* millis() counts whole milliseconds per tick. */
FW_STATIC_ASSERT(CFG_TICK_HZ > 0u && CFG_TICK_HZ <= 1000u && 1000u % CFG_TICK_HZ == 0u,
                 "CFG_TICK_HZ must divide 1000 (1000, 500, 250, 100, ...)");
FW_STATIC_ASSERT(HCLK_HZ / CFG_TICK_HZ <= 0x1000000u, "SysTick reload exceeds 24 bits");

static volatile uint32_t ticks;

void SysTick_Handler(void)
{
    ticks++;
}

void time_init(void)
{
    SysTick_Config(HCLK_HZ / CFG_TICK_HZ);
    NVIC_SetPriority(SysTick_IRQn, CFG_IRQ_PRIO_SYSTICK);
}

uint32_t millis(void)
{
    return ticks * (1000u / CFG_TICK_HZ);
}

/* Waits at least `ms` full milliseconds. The call usually arrives part-way
 * through a tick, so the first tick edge comes sooner than a whole tick later:
 * one more tick is waited for (as ST's HAL_Delay does). */
void delay_ms(uint32_t ms)
{
    if (ms == 0u) {
        return;
    }
    const uint32_t tick_ms = 1000u / CFG_TICK_HZ;
    /* Saturate rather than wrap for a delay of almost 2^32 ms. */
    const uint32_t wait = ms > UINT32_MAX - tick_ms ? UINT32_MAX : ms + tick_ms;
    uint32_t start = millis();
    while (millis() - start < wait) {
        __WFI();
    }
}
