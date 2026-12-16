/* rng.c - the true random number generator of the L5 and G5 (see rng.h), set
 * up with ST's values for NIST SP 800-90B (chip.h). */
#include "rng.h"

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

/* After a fault, RM0438 28.3.7: reset the conditioning, wait for CONDRST to
 * clear, clear SEIS, and if SECS is still set a new seed error came: start
 * again. A few rounds only: a generator that stays faulty is reported by the
 * next rng_read() (SECS still set) instead of being waited on here. */
#define RESTART_ROUNDS 4u

static void restart(void)
{
    for (uint32_t round = 0; round < RESTART_ROUNDS; round++) {
        configure();
        RNG->SR &= ~(RNG_SR_SEIS | RNG_SR_CEIS);
        if (!(RNG->SR & RNG_SR_SECS)) {
            break;
        }
    }
}

/* SECS and CECS are the current state: while one is set the output must not be
 * used. SEIS and CEIS only say that a fault happened; with the current state
 * clear the generator has recovered by itself (RM0438 SECS/CECS), ST's HAL
 * clears the flag and goes on. */
#define FAULT_NOW (RNG_SR_SECS | RNG_SR_CECS)
#define FAULT_SEEN (RNG_SR_SEIS | RNG_SR_CEIS)

enum fw_status rng_read(void *buf, size_t len)
{
    if (!CHIP_RNG_KERNEL_ON()) { /* switched off by Stop */
        RNG_CLK_ENABLE();
        /* The clock check needs a moment to see it; a fault that stays is
         * reported below. */
        (void)fw_wait_clear(&RNG->SR, RNG_SR_CECS);
    }
    uint8_t *out = buf;
    enum fw_status status = FW_OK;
    size_t done = 0;
    uint32_t start = millis();
    while (done < len) {
        uint32_t sr = RNG->SR;
        bool good = false;
        if (sr & FAULT_NOW) {
            status = FW_ERR_ENTROPY;
            break;
        }
        if (sr & FAULT_SEEN) {
            /* Recovered: drop the flags, and the word that may predate it. */
            RNG->SR &= ~FAULT_SEEN;
        } else if (sr & RNG_SR_DRDY) {
            uint32_t word = RNG->DR;
            /* A fault between the two reads makes the word worthless; so does
             * zero, which is what DR gives for a seed error in that gap
             * (RM0438 28.3.5). */
            if (!(RNG->SR & (FAULT_NOW | FAULT_SEEN)) && word != 0u) {
                for (int b = 0; b < 4 && done < len; b++, word >>= 8) {
                    out[done++] = (uint8_t)word;
                }
                start = millis();
                good = true;
            }
        }
        if (!good && millis() - start >= CFG_IO_TIMEOUT_MS) {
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
