/* rng.h - the chip's random number generator (L5, G5).
 *
 *   rng_init();                 // after time_init()
 *   uint8_t key[16];
 *   if (rng_read(key, sizeof key) != FW_OK) { // don't use `key` }
 *
 * Call it from one place at a time. */
#ifndef FW_RNG_H
#define FW_RNG_H

#include <stddef.h>

#include "status.h"

/* chip.h sets this where there is a generator. */
#ifndef FW_RNG_VERSION
#define FW_RNG_VERSION 0
#endif

/* chip.h sets these where not every clock setup can run the generator. */
#ifndef CHIP_RNG_CLOCK_OK
#define CHIP_RNG_CLOCK_OK  1
#define CHIP_RNG_CLOCK_MSG ""
#endif

#define rng_init()                                                             \
    do {                                                                       \
        FW_STATIC_ASSERT(FW_RNG_VERSION != 0, "this chip has no random number generator"); \
        FW_STATIC_ASSERT(CHIP_RNG_CLOCK_OK, CHIP_RNG_CLOCK_MSG);               \
        rng_setup();                                                           \
    } while (0)

void rng_setup(void); /* what rng_init() calls */
/* Fills `buf`, or returns FW_ERR_ENTROPY (the generator reported a fault; it is
 * restarted for the next call) or FW_ERR_TIMEOUT. On error `buf` is zeroed. */
enum fw_status rng_read(void *buf, size_t len);

#endif
