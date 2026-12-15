/* usart_v1.h - USART with SR/DR registers (F1, F2, F4, L1). */
#ifndef FW_USART_V1_H
#define FW_USART_V1_H

#include "fw.h"

/* Only meaningful on chips whose chip.h says FW_USART_VERSION == 1; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_USART_VERSION == 1

static inline void usart_ll_init(USART_TypeDef *u, uint32_t brr, bool rx_irq)
{
    u->CR1 = 0;
    u->BRR = brr;
    u->CR1 = USART_CR1_TE | USART_CR1_RE | (rx_irq ? USART_CR1_RXNEIE : 0u) | USART_CR1_UE;
}

static inline bool usart_ll_tx_ready(USART_TypeDef *u) { return u->SR & USART_SR_TXE; }
static inline bool usart_ll_tx_done(USART_TypeDef *u) { return u->SR & USART_SR_TC; }
static inline void usart_ll_tx(USART_TypeDef *u, uint8_t b) { u->DR = b; }
/* Only an SR read followed by a DR write clears TC by itself, and DMA never
 * reads SR. TC is cleared by writing 0; writing 1 leaves the other flags. */
static inline void usart_ll_tx_done_clear(USART_TypeDef *u) { u->SR = ~USART_SR_TC; }

static inline volatile void *usart_ll_tx_reg(USART_TypeDef *u) { return (volatile void *)(uintptr_t)&u->DR; }
static inline volatile void *usart_ll_rx_reg(USART_TypeDef *u) { return (volatile void *)(uintptr_t)&u->DR; }

/* Forget a stale byte and overrun before DMA reception starts. */
static inline void usart_ll_rx_clear(USART_TypeDef *u)
{
    (void)u->SR;
    (void)u->DR;
}

/* A byte was lost in the hardware. Ask before usart_ll_rx_irq(), which clears it. */
static inline bool usart_ll_rx_overrun(USART_TypeDef *u) { return u->SR & USART_SR_ORE; }

static inline bool usart_ll_rx_irq_enabled(USART_TypeDef *u) { return u->CR1 & USART_CR1_RXNEIE; }

static inline void usart_ll_rx_irq_enable(USART_TypeDef *u, bool on)
{
    u->CR1 = on ? (u->CR1 | USART_CR1_RXNEIE) : (u->CR1 & ~USART_CR1_RXNEIE);
}

/* Reading SR then DR also clears an overrun, so no separate step is needed. */
static inline int usart_ll_rx_irq(USART_TypeDef *u)
{
    uint32_t sr = u->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t b = (uint8_t)u->DR;
        return (sr & USART_SR_RXNE) ? b : -1;
    }
    return -1;
}

#endif /* FW_USART_VERSION */

#endif
