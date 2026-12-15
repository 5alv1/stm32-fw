/* SPI setup (drivers/spi_v*.c). Transfers on DMA are in test_dma.c. */
#include "sim.h"
#include "spi.h"

int main(void)
{
    static const uint8_t out[4] = {1, 2, 3, 4};

    spi_init(SPI_SPI1, 1000000u, 3);
#if FW_SPI_VERSION == 3
    CHECK(SPI1->CFG2 & SPI_CFG2_MASTER);
    CHECK(SPI1->CFG2 & SPI_CFG2_CPOL);
    /* The pins stay driven while SPE is off, which every DMA transfer does:
     * a floating SCK can clock the selected device. */
    CHECK(SPI1->CFG2 & SPI_CFG2_AFCNTR);
    CHECK(spi_transfer_dma(SPI_SPI1, out, NULL, sizeof out) == FW_OK);
    CHECK(SPI1->CFG2 & SPI_CFG2_AFCNTR);
#else
    CHECK(SPI1->CR1 & SPI_CR1_CPOL);
    (void)out;
#endif

    /* Lock-step transfer with a stale byte reported in the receive FIFO (the
     * memory cannot pop it, but the drain must stop after the FIFO depth) and
     * the bus always ready. */
#if FW_SPI_VERSION == 3
    HW(SPI1->SR) = SPI_SR_TXP | SPI_SR_RXP | SPI_SR_TXC;
#else
    HW(SPI1->SR) = SPI_SR_TXE | SPI_SR_RXNE;
#endif
    uint8_t back[4] = {0};
    CHECK(spi_transfer(SPI1, out, back, sizeof out) == FW_OK);
    return 0;
}
