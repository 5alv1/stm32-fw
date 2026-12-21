/* i2s.h - I2S audio on the SPI/I2S peripheral, streamed by DMA.
 *
 *   i2s_init(I2S_I2S2, I2S_MASTER_TX, I2S_PHILIPS, I2S_16, 48000u);
 *   static int16_t out[256];                  // left, right, left, right ...
 *   i2s_start(I2S_I2S2, out, 256u, DMA_CIRCULAR);   // plays out[] for ever
 *   ...
 *   i2s_stop(I2S_I2S2);
 *
 * The master clocks the bus (SCK = bit clock, WS = word select, SD = data, and
 * MCK when I2S_MCLK_OUT is set); the rate is computed at build time from the
 * peripheral's clock and a rate that cannot be reached to within 1 % is a
 * build error. A target takes its timing from the bus and ignores the rate.
 * The pins go in BOARD_PINS as AF pins (WS, CK, SD, optionally MCK).
 *
 * A sample is an int16_t for I2S_16 and I2S_16_EXT, an int32_t for I2S_24
 * and I2S_32 (buffer[i] = I2S_WORD(sample), see below). `nsamples` counts both
 * channels. Where 24 bits sit in the 32-bit word is the chip's rule: not
 * verified on hardware.
 *
 * Only on chips whose SPI has an I2S mode (F4: SPI2; G0: SPI1; G5: SPI1, SPI2);
 * on the others including this header is a build error. */
#ifndef FW_I2S_H
#define FW_I2S_H

#include "dma.h"
#include "status.h"
#include "tz_periph.h"

#ifndef CHIP_HAS_I2S
#error "i2s.h: this chip's SPI has no I2S mode (STM32F030 and STM32L5 have none: the L5 has SAI instead)"
#endif

/* mode: direction and role, in the encoding of I2SCFGR.I2SCFG (LL_I2S_MODE_*),
 * plus the flags below. */
#define I2S_SLAVE_TX  0u
#define I2S_SLAVE_RX  1u
#define I2S_MASTER_TX 2u
#define I2S_MASTER_RX 3u
#define I2S_MODE_MASK 3u
#define I2S_MCLK_OUT  (1u << 4) /* master: MCK = 256 * the sampling rate */
#define I2S_CK_HIGH   (1u << 5) /* SCK idles high */

/* standard */
#define I2S_PHILIPS 0u
#define I2S_MSB     1u /* MSB justified */
#define I2S_LSB     2u /* LSB justified */

/* format: data bits, and the channel (slot) length that goes with them */
#define I2S_16     0u /* 16 bits in 16 */
#define I2S_16_EXT 1u /* 16 bits in 32 */
#define I2S_24     2u /* 24 bits in 32 */
#define I2S_32     3u /* 32 bits in 32 */

/* The 24- and 32-bit samples of the F4 and G0 go through a 16-bit data register
 * in two halves, the upper one first, and DMA moves them in memory order: the
 * buffer needs the two half-words of an `int32_t` swapped. I2S_WORD(x) does that
 * there (and nothing on the G5, which has a 32-bit register); use it for every
 * 24/32-bit sample written to or read from a buffer, and for 16-bit ones not at
 * all. */
#if defined(FW_I2S_VERSION) && FW_I2S_VERSION == 1
#define I2S_WORD(x) ((int32_t)((((uint32_t)(x)) << 16) | (((uint32_t)(x)) >> 16)))
#else
#define I2S_WORD(x) ((int32_t)(x))
#endif

/* Bits on the bus per sampling period: two channels. */
#define I2S_FRAME_BITS(fmt) ((fmt) == I2S_16 ? 32u : 64u)

/* The prescaler, 2 * I2SDIV + ODD, rounded to the nearest. With MCK:
 * clk / (256 * rate); without: clk / (frame_bits * rate). The same arithmetic
 * as HAL_I2S_Init (stm32f4xx/g0xx) and I2S_SetAudioFrequency (G5); the HAL
 * divides the clock first and so can differ by one at a half
 * (tests/host/test_i2s.c compares). */
#define I2S_PRESCALER(clk, rate, fmt, mode)                                        \
    ((((mode) & I2S_MCLK_OUT)                                                      \
          ? ((uint64_t)(clk) + 128u * (uint64_t)((rate) ? (rate) : 1u)) /         \
                (256u * (uint64_t)((rate) ? (rate) : 1u))                          \
          : ((uint64_t)(clk) + (I2S_FRAME_BITS(fmt) / 2u) * (uint64_t)((rate) ? (rate) : 1u)) / \
                (I2S_FRAME_BITS(fmt) * (uint64_t)((rate) ? (rate) : 1u))))

/* The sampling rate you get. */
#define I2S_RATE(clk, rate, fmt, mode)                                             \
    ((uint32_t)((uint64_t)(clk) /                                                  \
                (I2S_PRESCALER(clk, rate, fmt, mode) *                             \
                 (((mode) & I2S_MCLK_OUT) ? 256u : I2S_FRAME_BITS(fmt)))))

/* Whether the rate is within 1 %, and the divider in range (I2SDIV 2..255). */
#define I2S_RATE_OK(clk, rate, fmt, mode)                                          \
    (I2S_PRESCALER(clk, rate, fmt, mode) >= 4u && I2S_PRESCALER(clk, rate, fmt, mode) <= 511u && \
     (uint64_t)I2S_RATE(clk, rate, fmt, mode) * 100u <= (uint64_t)(rate) * 101u && \
     (uint64_t)I2S_RATE(clk, rate, fmt, mode) * 100u >= (uint64_t)(rate) * 99u)

#define i2s_init(inst, mode, standard, format, rate)                                \
    do {                                                                            \
        FW_STATIC_ASSERT(((mode) & I2S_MODE_MASK) <= I2S_MASTER_RX,                 \
                         "I2S mode: I2S_SLAVE_TX/RX or I2S_MASTER_TX/RX");          \
        FW_STATIC_ASSERT((standard) <= I2S_LSB,                                     \
                         "I2S standard: I2S_PHILIPS, I2S_MSB or I2S_LSB");          \
        FW_STATIC_ASSERT((format) <= I2S_32, "I2S format: I2S_16 ... I2S_32");      \
        FW_STATIC_ASSERT(!((mode) & I2S_MCLK_OUT) || ((mode) & 2u),                 \
                         "I2S_MCLK_OUT is for a master");                           \
        FW_STATIC_ASSERT(!((mode) & 2u) ||                                          \
                             I2S_RATE_OK(FW_XCAT(inst, _CLK_HZ), rate, format, mode), \
                         "I2S rate not reachable within 1 % (or the divider is out of range) from this peripheral clock"); \
        FW_CHECK_NS_PERIPH(inst);                                                  \
        FW_XCAT(inst, _CLK_ENABLE)();                                               \
        i2s_setup(FW_XCAT(inst, _REG), (mode), (standard), (format),                \
                  (uint32_t)(I2S_PRESCALER(FW_XCAT(inst, _CLK_HZ), rate, format, mode) / 2u), \
                  (uint32_t)(I2S_PRESCALER(FW_XCAT(inst, _CLK_HZ), rate, format, mode) & 1u)); \
    } while (0)

/* Starts the stream in the direction i2s_init() chose. flags: 0 for one pass
 * (end it with i2s_wait()) or DMA_CIRCULAR. For a half/full callback call
 * dma_on_event(<inst>_TX_DMA or _RX_DMA, priority, handler) first: DMA_EV_HALF
 * means the first half of `buf` is free (TX) or full (RX). */
#define i2s_start(inst, buf, nsamples, flags)                                      \
    i2s_dma_start(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA), \
                  (buf), (nsamples), (flags))
/* One pass: waits until the last sample is out (or in), then stops. */
#define i2s_wait(inst) \
    i2s_dma_finish(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA))
/* Stops at once (a transmitter first finishes the frame on the bus). */
#define i2s_stop(inst) \
    i2s_dma_stop(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA))
/* Samples still to move; in a circular stream the next one is nsamples minus this. */
#define i2s_remaining(inst) \
    i2s_dma_remaining(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA))

void i2s_setup(SPI_TypeDef *s, uint32_t mode, uint32_t standard, uint32_t format, uint32_t div,
               uint32_t odd);
enum fw_status i2s_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, void *buf,
                             size_t nsamples, uint32_t flags);
enum fw_status i2s_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route);
void i2s_dma_stop(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route);
size_t i2s_dma_remaining(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route);

#endif
