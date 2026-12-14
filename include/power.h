/* power.h - Sleep, Stop and Standby.
 *
 *   pwr_sleep();      // CPU halted, clocks and peripherals run on
 *   pwr_stop();       // clocks off, RAM and registers kept; wake by pin interrupt
 *   pwr_standby(PWR_WKUP(1));   // almost everything off; waking is a reset
 *
 * Call uart_flush() or console_flush() first: a clock that stops cuts off
 * whatever is still being sent. See docs/hal/power.md. */
#ifndef FW_POWER_H
#define FW_POWER_H

#include "fw.h"

/* The mask bit of wake-up pin WKUPn (which pad that is: see the datasheet). */
#define PWR_WKUP(n) (1u << ((n) - 1))

/* Until the next interrupt (SysTick wakes it every millisecond). */
static inline void pwr_sleep(void)
{
    __DSB();
    __WFI();
}

/* Sleeps in Stop mode until an EXTI interrupt (gpio_irq_enable), then restores
 * the clock tree with clock_init(). millis() does not advance meanwhile.
 * Returns at once if an enabled interrupt is already pending. */
void pwr_stop(void);

/* Standby until a rising edge on one of the pins, or a reset. Does not return.
 * Disables SysTick and every interrupt, so that none can hold the chip awake. */
#define pwr_standby(pins)                                                  \
    do {                                                                   \
        FW_STATIC_ASSERT(((pins) & ~CHIP_WAKEUP_PINS) == 0u,               \
                         "this chip has no such wake-up pin");             \
        pwr_standby_enter(pins);                                           \
    } while (0)

__attribute__((noreturn)) void pwr_standby_enter(uint32_t pins);
/* True if this reset was a wake-up from Standby; clears the flag. */
bool pwr_woke_from_standby(void);

#if FW_WORLD == FW_WORLD_NS
/* The clocks belong to the secure image, which would have to restore them. */
#undef pwr_stop
#define pwr_stop() \
    FW_STATIC_ASSERT(0, "pwr_stop() is not available in a TrustZone non-secure image")
#endif

#endif
