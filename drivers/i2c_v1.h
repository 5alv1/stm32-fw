/* i2c_v1.h - bus timing for the CR1/SR1/CCR I2C block (F1, F2, F4, L1).
 * The "timing" word packs CR2.FREQ, CCR and TRISE. */
#ifndef FW_I2C_V1_H
#define FW_I2C_V1_H

#include "fw.h"

#if FW_I2C_VERSION == 1

#define I2C_FREQ_MHZ(clk) ((clk) / 1000000u)
/* Standard mode: SCL high = low = CCR clocks. Fast mode (duty 2): 1 + 2. */
#define I2C_CCR(clk, hz)                                                          \
    ((hz) <= 100000u ? (((clk) + 2u * (hz) - 1u) / (2u * (hz)) < 4u                \
                            ? 4u : ((clk) + 2u * (hz) - 1u) / (2u * (hz)))         \
                     : ((clk) + 3u * (hz) - 1u) / (3u * (hz)))
/* Maximum rise time: 1000 ns standard, 300 ns fast. */
#define I2C_TRISE(clk, hz) \
    ((hz) <= 100000u ? I2C_FREQ_MHZ(clk) + 1u : I2C_FREQ_MHZ(clk) * 300u / 1000u + 1u)

/* bits 0..5 FREQ, 8..13 TRISE, 16..27 CCR, 31 fast mode */
#define I2C_TIMING(clk, hz)                                                        \
    (I2C_FREQ_MHZ(clk) | (I2C_TRISE(clk, hz) << 8) | (I2C_CCR(clk, hz) << 16) |    \
     ((hz) > 100000u ? 0x80000000u : 0u))

#define I2C_TIMING_CHECK(clk, hz)                                                  \
    FW_STATIC_ASSERT(I2C_FREQ_MHZ(clk) >= ((hz) <= 100000u ? 2u : 4u) &&            \
                         I2C_FREQ_MHZ(clk) <= 50u && I2C_CCR(clk, hz) <= 0xFFFu,    \
                     "I2C speed not reachable from this peripheral clock")

#endif /* FW_I2C_VERSION */

#endif
