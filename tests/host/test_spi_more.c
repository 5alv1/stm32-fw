/* SPI clock polarity and phase (drivers/spi_v1.c, v2.c, v3.c): mode is
 * (CPOL << 1) | CPHA, and each bit must land in its own register bit. */
#include "sim.h"
#include "spi.h"

#if FW_SPI_VERSION == 3
#define MODE_REG(s) ((s)->CFG2)
#define MASTER_BIT SPI_CFG2_MASTER
#define POL SPI_CFG2_CPOL
#define PHA SPI_CFG2_CPHA
#else
#define MODE_REG(s) ((s)->CR1)
#define MASTER_BIT SPI_CR1_MSTR
#define POL SPI_CR1_CPOL
#define PHA SPI_CR1_CPHA
#endif

static void check_mode(uint32_t mode)
{
    HW(MODE_REG(SPI1)) = 0xFFFFFFFFu; /* nothing left over from before may count */
    spi_setup(SPI1, 3u, mode);
    uint32_t r = MODE_REG(SPI1);
    CHECK(((r & POL) != 0u) == ((mode & 2u) != 0u));
    CHECK(((r & PHA) != 0u) == ((mode & 1u) != 0u));
    CHECK(r & (MASTER_BIT));
}

int main(void)
{
    for (uint32_t m = 0; m < 4u; m++) {
        check_mode(m);
    }
    /* Through the macro, which also computes the divider. */
    spi_init(SPI_SPI1, 1000000u, 1);
    CHECK(!(MODE_REG(SPI1) & POL) && (MODE_REG(SPI1) & PHA));
    spi_init(SPI_SPI1, 1000000u, 2);
    CHECK((MODE_REG(SPI1) & POL) && !(MODE_REG(SPI1) & PHA));
    return 0;
}
