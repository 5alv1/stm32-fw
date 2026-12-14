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
    return 0;
}
