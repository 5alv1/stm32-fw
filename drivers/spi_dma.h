/* spi_dma.h - the two channels of a full-duplex DMA transfer, the same for
 * every SPI version. */
#ifndef FW_SPI_DMA_H
#define FW_SPI_DMA_H

#include "spi.h"

/* Receive first, so that nothing the transmit side clocks in is missed. */
static inline enum fw_status spi_dma_channels(volatile void *txreg, volatile void *rxreg,
                                              uint32_t tx_route, uint32_t rx_route,
                                              const void *tx, void *rx, size_t len)
{
    static const uint8_t idle = 0xFFu; /* sent when there is no tx buffer */
    static uint8_t sink;               /* receives when there is no rx buffer */

    enum fw_status st = dma_start(rx_route, rxreg, rx ? rx : &sink, len,
                                  DMA_FROM_PERIPH | (rx ? DMA_MEM_INC : 0u));
    if (st == FW_OK) {
        st = dma_start(tx_route, txreg, tx ? tx : &idle, len,
                       DMA_TO_PERIPH | (tx ? DMA_MEM_INC : 0u));
        if (st != FW_OK) {
            dma_stop(rx_route); /* not left armed on the caller's buffer */
        }
    }
    return st;
}

/* Every byte received means every byte went out. */
static inline enum fw_status spi_dma_complete(uint32_t tx_route, uint32_t rx_route)
{
    enum fw_status st = dma_wait(rx_route);
    dma_stop(rx_route);
    dma_stop(tx_route);
    return st;
}

#endif
