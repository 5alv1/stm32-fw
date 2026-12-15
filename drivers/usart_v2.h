/* usart_v2.h - USART/LPUART with ISR/ICR/RDR/TDR registers
 * (F0, F3, F7, G0, G4, H7, L0, L4, L5, U5, WB, ...). */
#ifndef FW_USART_V2_H
#define FW_USART_V2_H

#include "fw.h"

/* Only meaningful on chips whose chip.h says FW_USART_VERSION == 2; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_USART_VERSION == 2

/* Families with a FIFO renamed a few bits; the meaning is identical. */
#ifndef USART_ISR_RXNE
#define USART_ISR_RXNE USART_ISR_RXNE_RXFNE
#endif
#ifndef USART_ISR_TXE
#define USART_ISR_TXE USART_ISR_TXE_TXFNF
#endif
#ifndef USART_CR1_RXNEIE
#define USART_CR1_RXNEIE USART_CR1_RXNEIE_RXFNEIE
#endif

static inline void usart_ll_init(USART_TypeDef *u, uint32_t brr, bool rx_irq)
{
    u->CR1 = 0;
    u->BRR = brr;
    u->CR1 = USART_CR1_TE | USART_CR1_RE | (rx_irq ? USART_CR1_RXNEIE : 0u) | USART_CR1_UE;
}

static inline bool usart_ll_tx_ready(USART_TypeDef *u) { return u->ISR & USART_ISR_TXE; }
static inline bool usart_ll_tx_done(USART_TypeDef *u) { return u->ISR & USART_ISR_TC; }
static inline void usart_ll_tx(USART_TypeDef *u, uint8_t b) { u->TDR = b; }
static inline void usart_ll_tx_done_clear(USART_TypeDef *u) { u->ICR = USART_ICR_TCCF; }

static inline volatile void *usart_ll_tx_reg(USART_TypeDef *u) { return (volatile void *)(uintptr_t)&u->TDR; }
static inline volatile void *usart_ll_rx_reg(USART_TypeDef *u) { return (volatile void *)(uintptr_t)&u->RDR; }

/* Forget a stale byte and overrun before DMA reception starts. */
static inline void usart_ll_rx_clear(USART_TypeDef *u)
{
    u->ICR = USART_ICR_ORECF;
    (void)u->RDR;
}

/* A byte was lost in the hardware. Ask before usart_ll_rx_irq(), which clears it. */
static inline bool usart_ll_rx_overrun(USART_TypeDef *u) { return u->ISR & USART_ISR_ORE; }

static inline bool usart_ll_rx_irq_enabled(USART_TypeDef *u) { return u->CR1 & USART_CR1_RXNEIE; }

static inline void usart_ll_rx_irq_enable(USART_TypeDef *u, bool on)
{
    u->CR1 = on ? (u->CR1 | USART_CR1_RXNEIE) : (u->CR1 & ~USART_CR1_RXNEIE);
}

static inline int usart_ll_rx_irq(USART_TypeDef *u)
{
    uint32_t isr = u->ISR;
    if (isr & USART_ISR_ORE) {
        /* Must be cleared explicitly, or the interrupt fires forever. */
        u->ICR = USART_ICR_ORECF;
    }
    return (isr & USART_ISR_RXNE) ? (int)(uint8_t)u->RDR : -1;
}

#endif /* FW_USART_VERSION */

#endif
