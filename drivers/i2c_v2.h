/* i2c_v2.h - TIMINGR value for the ISR/TIMINGR I2C block (F0, F3, F7, G0, G4,
 * G5, L0, L4, L5, ...), worked out at compile time from the I2C-bus minimums:
 *
 *              SCL low : high   data setup + rise time
 *   <= 100 kHz     1 : 1         250 + 1000 ns
 *   <= 400 kHz     2 : 1         100 +  300 ns
 *
 * The real bus runs a little slower than asked (the block adds sync delays). */
#ifndef FW_I2C_V2_H
#define FW_I2C_V2_H

#include "fw.h"

#if FW_I2C_VERSION == 2

#define I2C_DIV_UP(a, b) (((a) + (b) - 1u) / (b))
#define I2C_MAX(a, b)    ((a) > (b) ? (a) : (b))

/* One SCL period, and its low and high parts, in kernel clocks. */
#define I2C_TOTAL(clk, hz)  I2C_DIV_UP(clk, hz)
#define I2C_LOW(clk, hz)    I2C_DIV_UP(I2C_TOTAL(clk, hz) * ((hz) <= 100000u ? 1u : 2u), \
                                       (hz) <= 100000u ? 2u : 3u)
#define I2C_HIGH(clk, hz)   (I2C_TOTAL(clk, hz) - I2C_LOW(clk, hz))
/* SCLDEL time in kernel clocks. */
#define I2C_SETUP(clk, hz) \
    ((uint32_t)I2C_DIV_UP((uint64_t)(clk) * ((hz) <= 100000u ? 1250u : 400u), 1000000000u))
/* Prescaler (PRESC + 1): SCLL/SCLH are 8 bits, SCLDEL 4 bits. */
#define I2C_PRESC(clk, hz) \
    I2C_MAX(I2C_DIV_UP(I2C_LOW(clk, hz), 256u), I2C_DIV_UP(I2C_SETUP(clk, hz), 16u))

#define I2C_TIMING(clk, hz)                                                          \
    (((I2C_PRESC(clk, hz) - 1u) << I2C_TIMINGR_PRESC_Pos) |                          \
     ((I2C_DIV_UP(I2C_SETUP(clk, hz), I2C_PRESC(clk, hz)) - 1u) << I2C_TIMINGR_SCLDEL_Pos) | \
     ((I2C_DIV_UP(I2C_HIGH(clk, hz), I2C_PRESC(clk, hz)) - 1u) << I2C_TIMINGR_SCLH_Pos) |    \
     ((I2C_DIV_UP(I2C_LOW(clk, hz), I2C_PRESC(clk, hz)) - 1u) << I2C_TIMINGR_SCLL_Pos))

#define I2C_TIMING_CHECK(clk, hz)                                                  \
    FW_STATIC_ASSERT(I2C_TOTAL(clk, hz) >= 16u && I2C_PRESC(clk, hz) <= 16u,       \
                     "I2C speed not reachable from this peripheral clock")

#endif /* FW_I2C_VERSION */

#endif
