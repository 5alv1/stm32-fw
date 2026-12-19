/* status.h - result codes, bounded register waits and a short busy delay.
 *
 * Every blocking driver call gives up after CFG_IO_TIMEOUT_MS without
 * progress. The timeout counts SysTick ticks, so call time_init() first and
 * don't block from an interrupt that SysTick cannot preempt. */
#ifndef FW_STATUS_H
#define FW_STATUS_H

#include "fw.h"
#include "fw_time.h"

#ifndef CFG_IO_TIMEOUT_MS
#define CFG_IO_TIMEOUT_MS 100u
#endif

enum fw_status {
    FW_OK = 0,
    FW_ERR_TIMEOUT, /* a flag never changed */
    FW_ERR_NACK,    /* I2C: nobody acknowledged */
    FW_ERR_BUS,     /* I2C: lost arbitration; DMA: transfer error */
    FW_ERR_RANGE,   /* flash: bad address, or the running program is there */
    FW_ERR_FLASH,   /* flash: the controller reported an error, or verify failed */
    FW_ERR_NO_HOST, /* USB: no host has set the device up */
    FW_ERR_ENTROPY, /* RNG: the generator reported a fault */
    FW_ERR_ARG,     /* AES: a key or tag length, or a counter, the unit cannot take */
    FW_ERR_AUTH,    /* AES-GCM: the tag does not match; no plaintext is released */
    FW_ERR_BUSY     /* I2C, SPI: a background transfer is already running, or the I2C bus is in use */
};

/* Wait until any bit of `mask` is set in *reg. */
static inline enum fw_status fw_wait_set(const volatile uint32_t *reg, uint32_t mask)
{
    uint32_t start = millis();
    while (!(*reg & mask)) {
        if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}

/* Wait until every bit of `mask` is clear in *reg. */
static inline enum fw_status fw_wait_clear(const volatile uint32_t *reg, uint32_t mask)
{
    uint32_t start = millis();
    while (*reg & mask) {
        if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}

/* At least `us` microseconds (every iteration takes more than one cycle). For
 * analog start-up times; needs no timer and no division at run time. */
static inline void fw_delay_us(uint32_t us)
{
    for (volatile uint32_t n = us * (HCLK_HZ / 1000000u); n != 0u; n--) {
    }
}

#endif
