/* rng.c - the true random number generator of the L5 and G5 (see rng.h), set
 * up with ST's values for NIST SP 800-90B (chip.h). */
#include "rng.h"

#define FAULTS (RNG_SR_SEIS | RNG_SR_CEIS | RNG_SR_SECS | RNG_SR_CECS)

/* Writes the configuration and enables the generator. The fields only take a
 * write that has CONDRST set, and the health test registers only while it stays
 * set; clearing it restarts the conditioning with fresh noise, which is also
 * the way out of a seed error. A wait that fails shows up in rng_read(). */
static void configure(void)
{
#ifdef RNG_SR_BUSY
    (void)fw_wait_clear(&RNG->SR, RNG_SR_BUSY);
#endif
    RNG->CR = CHIP_RNG_CR | RNG_CR_CONDRST; /* RNGEN off */
    CHIP_RNG_WRITE_TESTS();
    RNG->CR = CHIP_RNG_CR;
    (void)fw_wait_clear(&RNG->CR, RNG_CR_CONDRST);
    RNG->CR = CHIP_RNG_CR | RNG_CR_RNGEN;
}

void rng_setup(void)
{
    RNG_CLK_ENABLE();
    configure();
}

/* After a fault. */
static void restart(void)
{
    configure();
    RNG->SR &= ~(RNG_SR_SEIS | RNG_SR_CEIS);
}

enum fw_status rng_read(void *buf, size_t len)
{
    uint8_t *out = buf;
    enum fw_status status = FW_OK;
    size_t done = 0;
    uint32_t start = millis();
    while (done < len) {
        uint32_t sr = RNG->SR;
        if (sr & FAULTS) {
            status = FW_ERR_ENTROPY;
            break;
        }
        if (sr & RNG_SR_DRDY) {
            uint32_t word = RNG->DR;
            /* A fault between the two reads makes the word worthless. */
            if (RNG->SR & FAULTS) {
                status = FW_ERR_ENTROPY;
                break;
            }
            for (int b = 0; b < 4 && done < len; b++, word >>= 8) {
                out[done++] = (uint8_t)word;
            }
            start = millis();
        } else if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            status = FW_ERR_TIMEOUT;
            break;
        }
    }
    if (status != FW_OK) {
        for (size_t i = 0; i < len; i++) {
            out[i] = 0u;
        }
        restart();
    }
    return status;
}
