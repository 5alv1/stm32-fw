/* The random number generator and the DAC (drivers/rng.c, dac.c). */
#include "dac.h"
#include "rng.h"
#include "sim.h"

int main(void)
{
#if FW_RNG_VERSION
    uint8_t buf[10];
    HW(RCC->CR) = ~0u; /* oscillators "ready" */
#ifdef RCC_CRRCR_HSI48RDY
    HW(RCC->CRRCR) = RCC_CRRCR_HSI48RDY;
#endif
    rng_init();
    CHECK(RNG->CR & RNG_CR_RNGEN);
    HW(RNG->DR) = 0x04030201u;
    HW(RNG->SR) = RNG_SR_DRDY;
    CHECK(rng_read(buf, sizeof buf) == FW_OK);
    CHECK(buf[0] == 1u && buf[3] == 4u && buf[4] == 1u && buf[9] == 2u);
    /* A seed error: nothing usable comes back, and the generator restarts. */
    HW(RNG->SR) = RNG_SR_DRDY | RNG_SR_SEIS;
    CHECK(rng_read(buf, sizeof buf) == FW_ERR_ENTROPY);
    CHECK(buf[0] == 0u && buf[9] == 0u);
    CHECK((RNG->CR & (RNG_CR_RNGEN | RNG_CR_CONDRST)) == RNG_CR_RNGEN);
    CHECK(!(RNG->SR & RNG_SR_SEIS));
    /* Nothing ever arrives. */
    HW(RNG->SR) = 0u;
    CHECK(rng_read(buf, 1u) == FW_ERR_TIMEOUT);
#endif
#if FW_DAC_VERSION
    dac_init(DAC_DAC1, 1u);
    CHECK(DAC1->CR == DAC_CR_EN1);
    dac_write(DAC1, 1u, 1234u);
    CHECK(DAC1->DHR12R1 == 1234u);
    dac_write(DAC1, 1u, 60000u);
    CHECK(DAC1->DHR12R1 == 4095u);
#endif
    return 0;
}
