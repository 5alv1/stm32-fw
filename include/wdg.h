/* wdg.h - independent watchdog (IWDG), clocked by the LSI oscillator.
 *
 *   wdg_start(500u);      // reset unless fed at least every 500 ms
 *   for (;;) { ...; wdg_feed(); }
 *
 * Once started it cannot be stopped. LSI is imprecise (tens of percent on
 * some families): leave margin. Debugger halts do not freeze it unless you
 * set the DBGMCU freeze bit. */
#ifndef FW_WDG_H
#define FW_WDG_H

#include "status.h"

/* LSI ticks in `ms`, and the smallest prescaler (4 << pr) that fits 12 bits.
 * 64 bits wide on purpose: narrowed to 32 bits a period of more than about 37
 * hours (32 kHz LSI) would wrap and pass the range check as a short one. */
#define WDG_LSI_TICKS(ms) ((uint64_t)(ms) * CHIP_LSI_HZ / 1000u)
#define WDG_PR(ms)                                                                  \
    (WDG_LSI_TICKS(ms) / 4u <= 4096u ? 0u : WDG_LSI_TICKS(ms) / 8u <= 4096u ? 1u    \
     : WDG_LSI_TICKS(ms) / 16u <= 4096u ? 2u : WDG_LSI_TICKS(ms) / 32u <= 4096u ? 3u \
     : WDG_LSI_TICKS(ms) / 64u <= 4096u ? 4u : WDG_LSI_TICKS(ms) / 128u <= 4096u ? 5u : 6u)
#define WDG_RELOAD(ms) ((uint32_t)(WDG_LSI_TICKS(ms) / (4u << WDG_PR(ms)) - 1u))

#define wdg_start(ms)                                                             \
    do {                                                                          \
        FW_STATIC_ASSERT(WDG_LSI_TICKS(ms) >= 4u &&                               \
                             WDG_LSI_TICKS(ms) / (4u << WDG_PR(ms)) <= 4096u,     \
                         "watchdog period out of range");                         \
        wdg_setup(WDG_PR(ms), WDG_RELOAD(ms));                                    \
    } while (0)

enum fw_status wdg_setup(uint32_t pr, uint32_t reload);
void wdg_feed(void);

#endif
