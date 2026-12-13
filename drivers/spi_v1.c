/* spi_v1.c - SPI without FIFO or data-size field (F1, F2, F4). */
#include "spi.h"

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    s->CR1 = 0;
    s->CR2 = 0;
    /* Software NSS held high, so the block stays in master mode. */
    s->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (div_bits << SPI_CR1_BR_Pos) |
             ((mode & 2u) ? SPI_CR1_CPOL : 0u) | ((mode & 1u) ? SPI_CR1_CPHA : 0u);
    s->CR1 |= SPI_CR1_SPE;
}

enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len)
{
    const uint8_t *out = tx;
    uint8_t *in = rx;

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
    return fw_wait_clear(&s->SR, SPI_SR_BSY);
}
