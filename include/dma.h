/* dma.h - move data between a peripheral and memory without the CPU.
 *
 * Most code wants the peripheral calls built on this: uart_write_dma(),
 * uart_read_dma(), spi_transfer_dma(), adc_start_dma(). chip.h gives each of
 * them a route, a <PERIPH>_<INST>[_TX|_RX]_DMA value naming the controller,
 * channel (stream on F4) and request; define one yourself to move it. Two
 * transfers cannot share a channel at the same time: list the ones you use in
 * CFG_DMA_USES to have channels chosen, or checked, at build time.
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

/* ------------------------------------------- channels chosen at build time --
 * With CFG_DMA_USES (config.h or board.h) naming each transfer the program
 * makes, a route is its name plus _DMA:
 *
 *   #define CFG_DMA_USES(X) X(UART_USART1_TX) X(UART_USART1_RX) X(ADC_ADC1)
 *
 * Where any request can go to any channel (G0, L5, G5: CHIP_DMA_COUNT) each
 * entry gets its own, in chip.h's order. F0 and F4 keep their wiring. Either
 * way two entries on one channel, or a route that is not listed, fail the
 * build. FW_DMA_IGNORE_USES goes back to chip.h's defaults (used by tests). */
#if defined(CFG_DMA_USES) && !defined(FW_DMA_IGNORE_USES) && defined(CHIP_DMA_NAMES)
#define FW_DMA_ENUM_(n) FW_DMA_ID_##n,
enum { CHIP_DMA_NAMES(FW_DMA_ENUM_) FW_DMA_ID_END };
#define FW_DMA_BIT_(n) | (1u << FW_DMA_ID_##n)
enum { FW_DMA_USED = 0 CFG_DMA_USES(FW_DMA_BIT_) };

#ifdef CHIP_DMA_COUNT
_Static_assert(__builtin_popcount(FW_DMA_USED) <= CHIP_DMA_COUNT,
               "CFG_DMA_USES lists more transfers than the chip has DMA channels");
/* The n-th listed transfer takes the n-th channel. */
#define FW_DMA_NTH_(n) \
    (__builtin_popcount(FW_DMA_USED & ((1u << FW_DMA_ID_##n) - 1u)) % CHIP_DMA_COUNT)
#define FW_DMA_PLACE_(n, def) \
    DMA_ROUTE(CHIP_DMA_AUTO_CTRL(FW_DMA_NTH_(n)), CHIP_DMA_AUTO_CH(FW_DMA_NTH_(n)), DMA_ROUTE_REQ(def))
#else
#define FW_DMA_PLACE_(n, def) (def)
#endif

#define FW_DMA_PICK(n, def)                                                     \
    ((uint32_t)(FW_DMA_PLACE_(n, def) + 0u * sizeof(struct {                    \
        _Static_assert((FW_DMA_USED >> FW_DMA_ID_##n) & 1, #n " is not in CFG_DMA_USES"); \
        int unused; })))

/* Listed transfers per channel, 3 bits each, one word per controller. */
#define FW_DMA_COUNT_(c, r) (DMA_ROUTE_CTRL(r) == (c) ? 1u << (3u * DMA_ROUTE_CH(r)) : 0u)
#define FW_DMA_COUNT1_(n) +FW_DMA_COUNT_(1u, n##_DMA)
#define FW_DMA_COUNT2_(n) +FW_DMA_COUNT_(2u, n##_DMA)
enum {
    FW_DMA_COUNTS1 = 0 CFG_DMA_USES(FW_DMA_COUNT1_),
    FW_DMA_COUNTS2 = 0 CFG_DMA_USES(FW_DMA_COUNT2_)
};
#define FW_DMA_ALONE_(n)                                                        \
    _Static_assert((((DMA_ROUTE_CTRL(n##_DMA) == 1u ? FW_DMA_COUNTS1 : FW_DMA_COUNTS2) >> \
                    (3u * DMA_ROUTE_CH(n##_DMA))) & 7) == 1,                    \
                   "DMA clash: " #n " shares its channel with another entry of CFG_DMA_USES");
CFG_DMA_USES(FW_DMA_ALONE_)
#else
#define FW_DMA_PICK(n, def) (def)
#endif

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
 * NULL goes back to polling, also while a transfer runs. A DMA*_IRQHandler of
 * your own replaces this. */
void dma_on_event(uint32_t route, uint32_t priority, dma_fn handler);
#define dma_on_event(route, priority, handler)                                        \
    do {                                                                              \
        /* A constant NULL handler enables nothing. */                              \
        FW_CHECK_NS_IRQ_IF(__builtin_constant_p(route) && !__builtin_constant_p(handler), \
                           CHIP_DMA_IRQN(DMA_ROUTE_CTRL(route),          \
                                                      DMA_ROUTE_CH(route)));          \
        (dma_on_event)((route), (priority), (handler));                               \
    } while (0)

#endif
