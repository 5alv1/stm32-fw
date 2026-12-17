/* dma_ll.h - what each DMA controller version (dma_v*.c) does for dma.c. */
#ifndef FW_DMA_LL_H
#define FW_DMA_LL_H

#include "dma.h"

/* `irq`: enable the channel's interrupts too. Returns FW_ERR_RANGE if the
 * count does not fit. */
enum fw_status dma_ll_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                            uint32_t flags, bool irq);
/* The DMA_EV_* flags that are set, clearing them. */
uint32_t dma_ll_take_events(uint32_t route);
size_t dma_ll_remaining(uint32_t route);
/* A value that changes whenever the transfer moves, for dma_wait()'s timeout. */
uint32_t dma_ll_progress(uint32_t route);
/* Disable the channel and wait until it is really off. FW_ERR_TIMEOUT when it
 * never gets there; the channel is then left as it is (and dma_ll_start() must
 * not be called on it). */
enum fw_status dma_ll_stop(uint32_t route);
/* Clear every event flag of a channel that is off, without reporting them. */
void dma_ll_clear(uint32_t route);
/* The peripheral bit that raises the requests of the transfer just started on
 * `route` (dma.c). Cleared when dma_wait() or dma_stop() ends the transfer, and
 * by the next dma_start() on the channel: on the F0 the requests of all
 * peripherals on a channel are ORed, so one left enabled drives the next
 * transfer there (RM0360 10.3.2). */
void dma_request_owner(uint32_t route, volatile uint32_t *reg, uint32_t mask);
/* True while the transfer on `route` is one registered for `reg`. */
bool dma_request_owned(uint32_t route, const volatile uint32_t *reg);
/* Disable the channel's interrupts; a running transfer goes on. */
void dma_ll_irq_off(uint32_t route);
IRQn_Type dma_ll_irqn(uint32_t route);

#endif
