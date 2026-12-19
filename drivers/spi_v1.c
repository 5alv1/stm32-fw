/* spi_v1.c - SPI without FIFO or data-size field (F1, F2, F4). */
#include "spi_dma.h"

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    s->CR1 = 0;
    s->CR2 = 0;
    /* Software NSS held high, so the block stays in master mode. */
    s->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (div_bits << SPI_CR1_BR_Pos) |
             ((mode & 2u) ? SPI_CR1_CPOL : 0u) | ((mode & 1u) ? SPI_CR1_CPHA : 0u);
    s->CR1 |= SPI_CR1_SPE;
}

/* Target (as HAL_SPI_Init of stm32f4xx_hal_spi.c with SPI_MODE_SLAVE): MSTR = 0.
 * Hardware NSS (SSM = 0) frames the
 * transaction; software NSS selects the device for good with SSI = 0. */
void spi_target_setup(SPI_TypeDef *s, uint32_t mode, uint32_t nss)
{
    s->CR1 = 0;
    s->CR2 = 0;
    s->CR1 = ((nss == SPI_NSS_SOFT) ? SPI_CR1_SSM : 0u) |
             ((mode & 2u) ? SPI_CR1_CPOL : 0u) | ((mode & 1u) ? SPI_CR1_CPHA : 0u);
    s->CR1 |= SPI_CR1_SPE;
}

/* A target is not done while NSS stays low: BSY is the controller's business. */
static enum fw_status finish_bus(SPI_TypeDef *s)
{
    return (s->CR1 & SPI_CR1_MSTR) ? fw_wait_clear(&s->SR, SPI_SR_BSY) : FW_OK;
}

enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len)
{
    const uint8_t *out = tx;
    uint8_t *in = rx;

    /* A byte left by a timed-out call would answer this transfer. */
    if (s->SR & SPI_SR_RXNE) {
        (void)s->DR;
    }
    for (size_t i = 0; i < len; i++) {
        if (fw_wait_set(&s->SR, SPI_SR_TXE) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        s->DR = out ? out[i] : 0xFFu;
        if (fw_wait_set(&s->SR, SPI_SR_RXNE) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        uint8_t b = (uint8_t)s->DR;
        if (in) {
            in[i] = b;
        }
    }
    return finish_bus(s);
}

enum fw_status spi_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, const void *tx,
                             void *rx, size_t len)
{
    if (s->SR & SPI_SR_RXNE) {
        (void)s->DR; /* nothing stale in the receive register */
    }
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
