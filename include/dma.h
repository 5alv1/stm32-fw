/* dma.h - move data between a peripheral and memory without the CPU.
 *
 * Most code wants the peripheral calls built on this: uart_write_dma(),
 * uart_read_dma(), spi_transfer_dma(), adc_start_dma(). chip.h gives each of
 * them a route, a <PERIPH>_<INST>[_TX|_RX]_DMA value naming the controller,
 * channel (stream on F4) and request; define one yourself to move it. Two
 * transfers cannot share a channel at the same time.
 *
 * Buffers must stay valid (not on a stack that is left) until the transfer ends
 * or is stopped. In a TrustZone build use DMA from the non-secure image only. */
#ifndef FW_DMA_H
#define FW_DMA_H

#include "status.h"

#define DMA_ROUTE(ctrl, ch, req) \
    (((uint32_t)(ctrl) << 16) | ((uint32_t)(ch) << 8) | (uint32_t)(req))
#define DMA_ROUTE_CTRL(route) ((route) >> 16)
#define DMA_ROUTE_CH(route)   (((route) >> 8) & 0xFFu)
#define DMA_ROUTE_REQ(route)  ((route) & 0xFFu)

/* dma_start() flags; without a size flag items are bytes. */
#define DMA_FROM_PERIPH 0u
#define DMA_TO_PERIPH   (1u << 0)
#define DMA_MEM_INC     (1u << 1) /* otherwise the same item every time */
#define DMA_CIRCULAR    (1u << 2) /* start over at the end, until dma_stop() */
#define DMA_16BIT       (1u << 3)
#define DMA_32BIT       (1u << 4)

/* Events */
#define DMA_EV_HALF  (1u << 0)
#define DMA_EV_DONE  (1u << 1)
#define DMA_EV_ERROR (1u << 2)

typedef void (*dma_fn)(uint32_t events);

/* `count` items, at most 65535 bytes' worth. */
enum fw_status dma_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                         uint32_t flags);
/* Events since dma_start(). */
uint32_t dma_events(uint32_t route);
/* Items still to move. */
size_t dma_remaining(uint32_t route);
/* Until done. Stops the channel on an error, or after CFG_IO_TIMEOUT_MS
 * without progress. Not for circular transfers. */
enum fw_status dma_wait(uint32_t route);
void dma_stop(uint32_t route);
/* Call `handler` from the channel's interrupt. Set it before dma_start();
 * NULL goes back to polling. A DMA*_IRQHandler of your own replaces this. */
void dma_on_event(uint32_t route, uint32_t priority, dma_fn handler);

#endif
