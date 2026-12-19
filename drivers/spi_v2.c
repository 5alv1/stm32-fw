/* spi_v2.c - SPI with FIFO and CR2.DS data size (F0, F3, F7, G0, G4, L4, L5). */
#include "spi_dma.h"

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    s->CR1 = 0;
    /* DS = 0b0111: 8-bit frames. FRXTH: RXNE after one byte, not two. */
    s->CR2 = (7u << SPI_CR2_DS_Pos) | SPI_CR2_FRXTH;
    s->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (div_bits << SPI_CR1_BR_Pos) |
             ((mode & 2u) ? SPI_CR1_CPOL : 0u) | ((mode & 1u) ? SPI_CR1_CPHA : 0u);
    s->CR1 |= SPI_CR1_SPE;
}

/* Target (as HAL_SPI_Init of stm32f0xx_hal_spi.c with SPI_MODE_SLAVE): MSTR = 0.
 * Hardware NSS (SSM = 0) frames the
 * transaction; software NSS selects the device for good with SSI = 0. */
void spi_target_setup(SPI_TypeDef *s, uint32_t mode, uint32_t nss)
{
    s->CR1 = 0;
    s->CR2 = (7u << SPI_CR2_DS_Pos) | SPI_CR2_FRXTH;
    s->CR1 = ((nss == SPI_NSS_SOFT) ? SPI_CR1_SSM : 0u) |
             ((mode & 2u) ? SPI_CR1_CPOL : 0u) | ((mode & 1u) ? SPI_CR1_CPHA : 0u);
    s->CR1 |= SPI_CR1_SPE;
}

/* A target is not done while NSS stays low: BSY is the controller's business. */
static enum fw_status finish_bus(SPI_TypeDef *s)
{
    return (s->CR1 & SPI_CR1_MSTR) ? fw_wait_clear(&s->SR, SPI_SR_BSY) : FW_OK;
}

/* A byte left by a timed-out call would answer the next transfer. The receive
 * FIFO holds four bytes at most, so the loop is bounded. */
static void drain_rx(SPI_TypeDef *s)
{
    for (uint32_t n = 0; n < 4u && (s->SR & SPI_SR_RXNE); n++) {
        (void)*(volatile uint8_t *)&s->DR;
    }
}

enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len)
{
    drain_rx(s);
    const uint8_t *out = tx;
    uint8_t *in = rx;
    /* An 8-bit access moves one byte; a 16-bit one would pack two. */
    volatile uint8_t *dr = (volatile uint8_t *)&s->DR;

    for (size_t i = 0; i < len; i++) {
        if (fw_wait_set(&s->SR, SPI_SR_TXE) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        *dr = out ? out[i] : 0xFFu;
        if (fw_wait_set(&s->SR, SPI_SR_RXNE) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        uint8_t b = *dr;
        if (in) {
            in[i] = b;
        }
    }
    return finish_bus(s);
}

enum fw_status spi_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, const void *tx,
                             void *rx, size_t len)
{
    drain_rx(s); /* nothing stale in the receive FIFO */
    s->CR2 |= SPI_CR2_RXDMAEN;
    enum fw_status st = spi_dma_channels(&s->DR, &s->DR, tx_route, rx_route, tx, rx, len);
    if (st == FW_OK) {
        s->CR2 |= SPI_CR2_TXDMAEN;
    } else {
        s->CR2 &= ~SPI_CR2_RXDMAEN;
    }
    return st;
}

enum fw_status spi_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    enum fw_status st = spi_dma_complete(tx_route, rx_route);
    s->CR2 &= ~(SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN);
    return st != FW_OK ? st : finish_bus(s);
}
