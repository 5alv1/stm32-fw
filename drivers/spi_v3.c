/* spi_v3.c - SPI with CFG1/CFG2 and packet flags (G5, H5, H7, U5). */
#include "spi_dma.h"

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    s->CR1 = 0;
    /* Software NSS held high, set before MASTER so no mode fault fires. */
    s->CR1 = SPI_CR1_SSI;
    s->CFG1 = (7u << SPI_CFG1_DSIZE_Pos) | (div_bits << SPI_CFG1_MBR_Pos);
    /* AFCNTR: keep driving the pins while SPE is off, as it is around every
     * DMA transfer; a floating SCK can clock a selected device. */
    s->CFG2 = SPI_CFG2_MASTER | SPI_CFG2_SSM | SPI_CFG2_AFCNTR |
              ((mode & 2u) ? SPI_CFG2_CPOL : 0u) | ((mode & 1u) ? SPI_CFG2_CPHA : 0u);
    s->CR2 = 0; /* TSIZE = 0: endless transfer, one CSTART covers every call */
    s->CR1 |= SPI_CR1_SPE;
    s->CR1 |= SPI_CR1_CSTART;
}

enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len)
{
    const uint8_t *out = tx;
    uint8_t *in = rx;
    volatile uint8_t *txdr = (volatile uint8_t *)&s->TXDR;
    volatile uint8_t *rxdr = (volatile uint8_t *)&s->RXDR;

    for (size_t i = 0; i < len; i++) {
        if (fw_wait_set(&s->SR, SPI_SR_TXP) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        *txdr = out ? out[i] : 0xFFu;
        /* The byte has been received only once the last clock is out. */
        if (fw_wait_set(&s->SR, SPI_SR_RXP) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        uint8_t b = *rxdr;
        if (in) {
            in[i] = b;
        }
    }
    return FW_OK;
}

/* CFG1 can only change while the peripheral is off. */
static void restart(SPI_TypeDef *s, uint32_t dma_bits)
{
    s->CR1 &= ~SPI_CR1_SPE;
    s->CFG1 = (s->CFG1 & ~(SPI_CFG1_TXDMAEN | SPI_CFG1_RXDMAEN)) | dma_bits;
}

static void go(SPI_TypeDef *s)
{
    s->CR1 |= SPI_CR1_SPE;
    s->CR1 |= SPI_CR1_CSTART;
}

enum fw_status spi_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, const void *tx,
                             void *rx, size_t len)
{
    restart(s, SPI_CFG1_RXDMAEN);
    enum fw_status st = spi_dma_channels(&s->TXDR, (volatile void *)(uintptr_t)&s->RXDR, tx_route, rx_route, tx, rx, len);
    if (st == FW_OK) {
        s->CFG1 |= SPI_CFG1_TXDMAEN;
    } else {
        s->CFG1 &= ~SPI_CFG1_RXDMAEN;
    }
    go(s);
    return st;
}

enum fw_status spi_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    enum fw_status st = spi_dma_complete(tx_route, rx_route);
    restart(s, 0u);
    go(s);
    return st;
}
