/* spi.h - SPI controller (master or target), 8-bit frames, MSB first.
 *
 *   spi_init(SPI_SPI1, 1000000u, 0);      // at most 1 MHz, SPI mode 0
 *   pin_write(PIN_CS, false);
 *   spi_transfer(SPI1, tx, rx, n);
 *   pin_write(PIN_CS, true);
 *
 * SCK/MISO/MOSI go in BOARD_PINS as AF pins; chip select is a plain OUT pin
 * that you drive yourself.
 *
 * In the background, with a completion function (called from the interrupt):
 *
 *   spi_irq_enable(SPI_SPI1, 2u);         // once, after spi_init(); priority 2
 *   spi_transfer_irq(SPI1, tx, rx, n, on_done);   // on_done(enum fw_status)
 *
 * As a target (what a controller's SCK, MOSI and chip select drive), the same
 * transfer calls apply; the bus clock then comes from the other side:
 *
 *   spi_target_init(SPI_SPI1, 0, SPI_NSS_PIN);
 *   spi_transfer_irq(SPI1, reply, request, n, on_done);
 *
 * NSS (the chip-select input) goes in BOARD_PINS as an AF pin. */
#ifndef FW_SPI_H
#define FW_SPI_H

#include "dma.h"
#include "status.h"
#include "tz_periph.h"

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
        FW_CHECK_NS_PERIPH(inst);                                                 \
        FW_XCAT(inst, _CLK_ENABLE)();                                              \
        spi_setup(FW_XCAT(inst, _REG), SPI_DIV_BITS(FW_XCAT(inst, _CLK_HZ), max_hz), (mode)); \
    } while (0)

/* Target: no clock divider, the controller supplies SCK. nss is SPI_NSS_PIN
 * (the NSS input frames each transaction; high means not selected) or
 * SPI_NSS_SOFT (always selected, for a bus of two devices with no select). */
#define SPI_NSS_PIN  0u
#define SPI_NSS_SOFT 1u
#define spi_target_init(inst, mode, nss)                                           \
    do {                                                                           \
        FW_STATIC_ASSERT((mode) >= 0 && (mode) <= 3, "SPI mode is 0..3");          \
        FW_STATIC_ASSERT((nss) == SPI_NSS_PIN || (nss) == SPI_NSS_SOFT,            \
                         "SPI target: nss is SPI_NSS_PIN or SPI_NSS_SOFT");        \
        FW_CHECK_NS_PERIPH(inst);                                                 \
        FW_XCAT(inst, _CLK_ENABLE)();                                              \
        spi_target_setup(FW_XCAT(inst, _REG), (mode), (nss));                      \
    } while (0)

/* Like spi_transfer(), in the background: end it with spi_dma_wait(). */
#define spi_transfer_dma(inst, tx, rx, len)                                        \
    spi_dma_start(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA),                     \
                  FW_XCAT(inst, _RX_DMA), (tx), (rx), (len))
#define spi_dma_wait(inst) \
    spi_dma_finish(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA))

enum fw_status spi_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, const void *tx,
                             void *rx, size_t len);
/* Waits for the last byte, then returns the port to spi_transfer(). */
enum fw_status spi_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route);

/* Enables the instance's interrupt for spi_transfer_irq(). A build error in a
 * TrustZone non-secure image unless the line is in CFG_TZ_NS_IRQS. */
#define spi_irq_enable(inst, priority)                    \
    do {                                                  \
        FW_CHECK_NS_IRQ(FW_XCAT(inst, _IRQN));            \
        NVIC_SetPriority(FW_XCAT(inst, _IRQN), (priority)); \
        NVIC_EnableIRQ(FW_XCAT(inst, _IRQN));             \
    } while (0)

/* Called from the interrupt when the transfer ends: FW_OK, or FW_ERR_BUS
 * (receive overrun, or a master that lost NSS). May start the next transfer. */
typedef void (*spi_done_fn)(enum fw_status status);

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode);
void spi_target_setup(SPI_TypeDef *s, uint32_t mode, uint32_t nss);
/* Full duplex. tx == NULL sends 0xFF; rx == NULL discards what arrives. As a
 * target it waits for the controller (FW_ERR_TIMEOUT after CFG_IO_TIMEOUT_MS
 * without a clock) and does not wait for NSS to rise. */
enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len);

/* The same transfer, in the background. Returns at once: FW_OK (started),
 * FW_ERR_BUSY (an earlier one is still running) or FW_ERR_RANGE (len is 0).
 * `done` may be NULL; spi_irq_status() gives the result too. Not together with
 * spi_transfer_dma() on one port. The buffers must stay valid until it ends. */
enum fw_status spi_transfer_irq(SPI_TypeDef *s, const void *tx, void *rx, size_t len,
                                spi_done_fn done);
/* FW_ERR_BUSY while running, else the result of the last transfer_irq. */
enum fw_status spi_irq_status(SPI_TypeDef *s);
/* Stops the running transfer (status FW_ERR_BUS); the port is usable again, but
 * a controller's frame that is half sent stays half sent: call spi_init(). */
void spi_irq_abort(SPI_TypeDef *s);

#endif
