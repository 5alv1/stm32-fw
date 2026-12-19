/* spi_ll.h - the flags and data registers that spi_irq.c uses, per SPI IP
 * version (the same split as spi_v1/v2/v3.c). Frames are 8 bits. */
#ifndef FW_SPI_LL_H
#define FW_SPI_LL_H

#include "spi.h"

#if FW_SPI_VERSION == 3

static inline bool spi_ll_rx_ready(SPI_TypeDef *s) { return (s->SR & SPI_SR_RXP) != 0u; }
static inline bool spi_ll_tx_ready(SPI_TypeDef *s) { return (s->SR & SPI_SR_TXP) != 0u; }
static inline uint8_t spi_ll_get(SPI_TypeDef *s) { return *(volatile uint8_t *)&s->RXDR; }
static inline void spi_ll_put(SPI_TypeDef *s, uint8_t b) { *(volatile uint8_t *)&s->TXDR = b; }
static inline bool spi_ll_is_master(SPI_TypeDef *s) { return (s->CFG2 & SPI_CFG2_MASTER) != 0u; }
/* Overrun and mode fault; underrun (a target that was late) is not an error
 * of the transfer, the peripheral sends its UDRDR pattern. */
static inline bool spi_ll_error(SPI_TypeDef *s) { return (s->SR & (SPI_SR_OVR | SPI_SR_MODF)) != 0u; }
static inline void spi_ll_clear_error(SPI_TypeDef *s) { s->IFCR = SPI_IFCR_OVRC | SPI_IFCR_MODFC; }
static inline void spi_ll_irq_on(SPI_TypeDef *s)
{
    s->IER |= SPI_IER_RXPIE | SPI_IER_OVRIE | SPI_IER_MODFIE;
}
static inline void spi_ll_irq_tx(SPI_TypeDef *s, bool on)
{
    if (on) {
        s->IER |= SPI_IER_TXPIE;
    } else {
        s->IER &= ~SPI_IER_TXPIE;
    }
}
static inline void spi_ll_irq_off(SPI_TypeDef *s)
{
    s->IER &= ~(SPI_IER_RXPIE | SPI_IER_TXPIE | SPI_IER_OVRIE | SPI_IER_MODFIE);
}
static inline bool spi_ll_irq_is_on(SPI_TypeDef *s) { return (s->IER & SPI_IER_RXPIE) != 0u; }
/* Frames still on the bus after the last one was received: none (RXP means the
 * last clock is out). */
static inline bool spi_ll_busy(SPI_TypeDef *s) { (void)s; return false; }

#else /* version 1 and 2: SR.TXE/RXNE, CR2 interrupt enables */

static inline bool spi_ll_rx_ready(SPI_TypeDef *s) { return (s->SR & SPI_SR_RXNE) != 0u; }
static inline bool spi_ll_tx_ready(SPI_TypeDef *s) { return (s->SR & SPI_SR_TXE) != 0u; }
#if FW_SPI_VERSION == 1
static inline uint8_t spi_ll_get(SPI_TypeDef *s) { return (uint8_t)s->DR; }
static inline void spi_ll_put(SPI_TypeDef *s, uint8_t b) { s->DR = b; }
#else
/* An 8-bit access moves one byte; a 16-bit one would pack two. */
static inline uint8_t spi_ll_get(SPI_TypeDef *s) { return *(volatile uint8_t *)&s->DR; }
static inline void spi_ll_put(SPI_TypeDef *s, uint8_t b) { *(volatile uint8_t *)&s->DR = b; }
#endif
static inline bool spi_ll_is_master(SPI_TypeDef *s) { return (s->CR1 & SPI_CR1_MSTR) != 0u; }
static inline bool spi_ll_error(SPI_TypeDef *s) { return (s->SR & (SPI_SR_OVR | SPI_SR_MODF)) != 0u; }
/* OVR: read DR, then SR (__HAL_SPI_CLEAR_OVRFLAG). MODF: read SR, then write
 * CR1 (__HAL_SPI_CLEAR_MODFFLAG); a mode fault also cleared MSTR and SPE, so a
 * master needs spi_init() again, which spi_irq_status() reports as FW_ERR_BUS. */
static inline void spi_ll_clear_error(SPI_TypeDef *s)
{
    (void)*(volatile uint8_t *)&s->DR;
    (void)s->SR;
    s->CR1 = s->CR1;
}
static inline void spi_ll_irq_on(SPI_TypeDef *s) { s->CR2 |= SPI_CR2_RXNEIE | SPI_CR2_ERRIE; }
static inline void spi_ll_irq_tx(SPI_TypeDef *s, bool on)
{
    if (on) {
        s->CR2 |= SPI_CR2_TXEIE;
    } else {
        s->CR2 &= ~SPI_CR2_TXEIE;
    }
}
static inline void spi_ll_irq_off(SPI_TypeDef *s)
{
    s->CR2 &= ~(SPI_CR2_RXNEIE | SPI_CR2_TXEIE | SPI_CR2_ERRIE);
}
static inline bool spi_ll_irq_is_on(SPI_TypeDef *s) { return (s->CR2 & SPI_CR2_RXNEIE) != 0u; }
static inline bool spi_ll_busy(SPI_TypeDef *s) { return (s->SR & SPI_SR_BSY) != 0u; }

#endif

#endif
