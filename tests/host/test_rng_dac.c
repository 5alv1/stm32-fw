/* The random number generator and the DAC (drivers/rng.c, dac.c). */
#include "dac.h"
#include "rng.h"
#include "sim.h"

int main(void)
{
#if FW_RNG_VERSION && CHIP_RNG_CLOCK_OK /* else rng_init() does not build */
    uint8_t buf[10];
    HW(RCC->CR) = ~0u; /* oscillators "ready" */
#ifdef RCC_CRRCR_HSI48RDY
    HW(RCC->CRRCR) = RCC_CRRCR_HSI48RDY;
#endif
    HW(RNG->CR) = 0x00800D00u; /* a configuration that must be replaced */
    rng_init();
    /* ST's NIST values, the health tests' included, and out of reset. */
    CHECK(RNG->CR == (CHIP_RNG_CR | RNG_CR_RNGEN));
#ifdef RNG_CAND_NIST_CR_VALUE
    CHECK(CHIP_RNG_CR == 0x08451F00u);
    CHECK(RNG->NSCR == 0x1FFu && RNG->HTCR[0] == 0xAAC7u);
#else
    CHECK(CHIP_RNG_CR == 0x00F00D00u);
    CHECK(RNG->HTCR == 0xA2B3u);
#endif
    HW(RNG->DR) = 0x04030201u;
    HW(RNG->SR) = RNG_SR_DRDY;
    CHECK(rng_read(buf, sizeof buf) == FW_OK);
    CHECK(buf[0] == 1u && buf[3] == 4u && buf[4] == 1u && buf[9] == 2u);
    /* A seed error: nothing usable comes back, and the generator restarts. */
    HW(RNG->SR) = RNG_SR_DRDY | RNG_SR_SEIS;
    CHECK(rng_read(buf, sizeof buf) == FW_ERR_ENTROPY);
    CHECK(buf[0] == 0u && buf[9] == 0u);
    CHECK(RNG->CR == (CHIP_RNG_CR | RNG_CR_RNGEN));
    CHECK(!(RNG->SR & RNG_SR_SEIS));
    /* Nothing ever arrives. */
    HW(RNG->SR) = 0u;
    CHECK(rng_read(buf, 1u) == FW_ERR_TIMEOUT);
#endif
#if FW_DAC_VERSION
    /* Above 80 MHz the DAC must be told: HFSEL, in CR on L5, in MCR on G5. */
#ifdef DAC_CR_HFSEL
    uint32_t hf = HCLK_HZ > 80000000u ? DAC_CR_HFSEL : 0u;
    DAC1->CR = hf ^ DAC_CR_HFSEL; /* a stale value is replaced */
#else
    uint32_t hf = 0u;
#endif
    dac_init(DAC_DAC1, 1u);
    CHECK(DAC1->CR == (DAC_CR_EN1 | hf));
#ifdef DAC_MCR_HFSEL
    CHECK((DAC1->MCR & DAC_MCR_HFSEL) >> DAC_MCR_HFSEL_Pos ==
          (HCLK_HZ >= 160000000u ? 2u : HCLK_HZ >= 80000000u ? 1u : 0u));
#ifdef CHIP_DAC_HFSEL_FOR
    /* RM0514: 000 below 80 MHz, 001 from 80 MHz, 010 from 160 MHz. */
    CHECK(CHIP_DAC_HFSEL_FOR(79999999u) == 0u);
    CHECK(CHIP_DAC_HFSEL_FOR(80000000u) == (1u << DAC_MCR_HFSEL_Pos));
    CHECK(CHIP_DAC_HFSEL_FOR(159999999u) == (1u << DAC_MCR_HFSEL_Pos));
    CHECK(CHIP_DAC_HFSEL_FOR(160000000u) == (2u << DAC_MCR_HFSEL_Pos));
#endif
#endif
    dac_write(DAC1, 1u, 1234u);
    CHECK(DAC1->DHR12R1 == 1234u);
    dac_write(DAC1, 1u, 60000u);
    CHECK(DAC1->DHR12R1 == 4095u);
#endif
    return 0;
}
