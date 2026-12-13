/* spi.h - SPI controller (master), 8-bit frames, MSB first.
 *
 *   spi_init(SPI_SPI1, 1000000u, 0);      // at most 1 MHz, SPI mode 0
 *   pin_write(PIN_CS, false);
 *   spi_transfer(SPI1, tx, rx, n);
 *   pin_write(PIN_CS, true);
 *
 * SCK/MISO/MOSI go in BOARD_PINS as AF pins; chip select is a plain OUT pin
 * that you drive yourself. */
#ifndef FW_SPI_H
#define FW_SPI_H

#include "status.h"

/* The divider is 2 << n: smallest n (0..7) that keeps SCK at or under max_hz. */
#define SPI_DIV_BITS(clk, max_hz)                                                  \
    ((clk) / 2u <= (max_hz) ? 0u : (clk) / 4u <= (max_hz) ? 1u                     \
     : (clk) / 8u <= (max_hz) ? 2u : (clk) / 16u <= (max_hz) ? 3u                  \
     : (clk) / 32u <= (max_hz) ? 4u : (clk) / 64u <= (max_hz) ? 5u                 \
     : (clk) / 128u <= (max_hz) ? 6u : 7u)

/* mode: 0..3, i.e. (CPOL << 1) | CPHA. */
#define spi_init(inst, max_hz, mode)                                               \
    do {                                                                           \
        FW_STATIC_ASSERT(FW_XCAT(inst, _CLK_HZ) / 256u <= (max_hz),                \
                         "SPI clock too slow for this peripheral clock");          \
        FW_STATIC_ASSERT((mode) >= 0 && (mode) <= 3, "SPI mode is 0..3");          \
        FW_XCAT(inst, _CLK_ENABLE)();                                              \
        spi_setup(FW_XCAT(inst, _REG), SPI_DIV_BITS(FW_XCAT(inst, _CLK_HZ), max_hz), (mode)); \
    } while (0)

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode);
/* Full duplex. tx == NULL sends 0xFF; rx == NULL discards what arrives. */
enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len);

#endif
