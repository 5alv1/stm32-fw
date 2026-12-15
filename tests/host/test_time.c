/* delay_ms (core/time.c): never returns early, whatever part of a tick the
 * call starts in. The real file is compiled here with its millis() renamed, as
 * the host tests have their own (sim.c); WFI advances a simulated clock to the
 * next tick edge. */
#define millis time_millis
#include "../../core/time.c"
#undef millis

#include "sim.h"

#define TICK_US (1000000u / CFG_TICK_HZ)

static uint64_t now_us, wfis;
static uint32_t next_edge_us;

static void wfi(void)
{
    wfis++;
    now_us += next_edge_us;
    next_edge_us = TICK_US;
    SysTick_Handler();
}

/* Starts `phase` microseconds before the next tick edge. */
static uint64_t run(uint32_t ms, uint32_t phase)
{
    next_edge_us = phase;
    uint64_t t0 = now_us;
    wfis = 0;
    delay_ms(ms);
    return now_us - t0;
}

int main(void)
{
    sim_wfi = wfi;

    CHECK(run(0u, 5u) == 0u && wfis == 0u); /* zero returns at once */

    for (uint32_t ms = 1u; ms <= 5u; ms++) {
        for (uint32_t phase = 1u; phase <= TICK_US; phase += (TICK_US / 10u) ? TICK_US / 10u : 1u) {
            CHECK(run(ms, phase) >= (uint64_t)ms * 1000u);
            CHECK(run(ms, phase) <= (uint64_t)ms * 1000u + TICK_US + 1u);
        }
        CHECK(run(ms, 1u) >= (uint64_t)ms * 1000u); /* the worst case: edge at once */
    }

#if CFG_TICK_HZ == 1000u
    /* millis() wraps in the middle of the wait. */
    ticks = 0xFFFFFFFEu;
    CHECK(run(10u, 1u) >= 10000u);
    CHECK(ticks == 0xFFFFFFFEu + 11u);
#endif
    return 0;
}
