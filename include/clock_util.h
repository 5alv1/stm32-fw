/* clock_util.h - constant-expression helpers shared by chip/<fam>/chip.h. */
#ifndef FW_CLOCK_UTIL_H
#define FW_CLOCK_UTIL_H

/* Smallest power-of-two divider (1..16) that keeps a bus at or under its limit. */
#define CLK_BUS_DIV(hz, max)                                                          \
    ((hz) <= (max) ? 1u : (hz) / 2u <= (max) ? 2u : (hz) / 4u <= (max) ? 4u            \
                                                  : (hz) / 8u <= (max) ? 8u : 16u)

/* RCC_CFGR PPRE field encoding, identical on every family with a 3-bit PPRE. */
#define CLK_PPRE_BITS(div) \
    ((div) == 1u ? 0u : (div) == 2u ? 4u : (div) == 4u ? 5u : (div) == 8u ? 6u : 7u)

/* Timers on an APB bus run at 2x the bus clock whenever its prescaler is not 1. */
#define CLK_TIM_HZ(apb_hz, div) ((div) == 1u ? (apb_hz) : 2u * (apb_hz))

/* Smallest even divider 2..8 that puts the VCO at or above its minimum. */
#define CLK_EVEN_DIV_FOR_VCO(out, vco_min)                                             \
    ((out) * 2u >= (vco_min) ? 2u : (out) * 4u >= (vco_min) ? 4u                        \
                                  : (out) * 6u >= (vco_min) ? 6u : 8u)

#endif
