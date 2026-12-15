/* Watchdog period maths (include/wdg.h). */
#include "sim.h"
#include "wdg.h"

int main(void)
{
    /* Narrowed to 32 bits, 4e9 ms of LSI ticks would wrap to a short period
     * and pass the range check; the value must stay whole. */
    CHECK(WDG_LSI_TICKS(4000000000u) == (uint64_t)4000000000u * CHIP_LSI_HZ / 1000u);
    CHECK(WDG_LSI_TICKS(4000000000u) > 0xFFFFFFFFu);
    CHECK(!(WDG_LSI_TICKS(4000000000u) / (4u << WDG_PR(4000000000u)) <= 4096u));
    /* A normal one: 500 ms. */
    CHECK(WDG_LSI_TICKS(500u) == (uint64_t)500u * CHIP_LSI_HZ / 1000u);
    CHECK(WDG_LSI_TICKS(500u) / (4u << WDG_PR(500u)) <= 4096u);
    CHECK(WDG_RELOAD(500u) == WDG_LSI_TICKS(500u) / (4u << WDG_PR(500u)) - 1u);
    return 0;
}
