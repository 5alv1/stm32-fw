/* rng.c - the true random number generator of the L5 and G5 (see rng.h), left
 * in its reset configuration. */
#include "rng.h"

#define FAULTS (RNG_SR_SEIS | RNG_SR_CEIS | RNG_SR_SECS | RNG_SR_CECS)

void rng_setup(void)
{
    RNG_CLK_ENABLE();
    RNG->CR |= RNG_CR_RNGEN;
}

/* After a fault: clear the flags and reset the conditioning, which starts over
 * with fresh noise. */
static void restart(void)
{
    RNG->SR &= ~(RNG_SR_SEIS | RNG_SR_CEIS);
    uint32_t cr = RNG->CR & ~RNG_CR_RNGEN;
    RNG->CR = cr | RNG_CR_CONDRST;
    RNG->CR = cr & ~RNG_CR_CONDRST;
    for (uint32_t n = 0; n < 100000u && (RNG->CR & RNG_CR_CONDRST); n++) {
    }
    RNG->CR = (cr & ~RNG_CR_CONDRST) | RNG_CR_RNGEN;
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
