/* I2C v2 transfers longer than 255 bytes (drivers/i2c_v2.c): NBYTES is 8 bits,
 * so every chunk but the last is 255 bytes with RELOAD set, and CR2 is
 * rewritten (NBYTES, and RELOAD cleared for the last chunk) when TCR comes.
 * The test holds TXIS, RXNE, TCR, TC and STOPF all set, so the driver never
 * waits, and reads the order of CR2 stores from the write log (wlog.h). */
#include "i2c.h"
#include "sim.h"
#include "wlog.h"

#if FW_I2C_VERSION == 2

#define ADDR 0x48u
static uint8_t buf[600];

/* The CR2 values a transfer of `len` bytes must produce, then the final STOP. */
static void check_cr2(size_t len, bool read)
{
    uint32_t base = (ADDR << 1) | (read ? I2C_CR2_RD_WRN : 0u);
    unsigned k = 0;
    size_t left = len;
    bool first = true;
    for (;;) {
        uint32_t want = base | (first ? I2C_CR2_START : 0u);
        if (left > 255u) {
            want |= (255u << I2C_CR2_NBYTES_Pos) | I2C_CR2_RELOAD;
            left -= 255u;
        } else {
            want |= (uint32_t)left << I2C_CR2_NBYTES_Pos;
            left = 0;
        }
        CHECK(wlog_val(&I2C1->CR2, k) == want);
        k++;
        first = false;
        if (!want || !(want & I2C_CR2_RELOAD)) {
            break;
        }
    }
    /* The last store is the STOP, with the final chunk's fields kept. */
    CHECK(wlog_count(&I2C1->CR2) == k + 1u);
    CHECK(wlog_val(&I2C1->CR2, k) & I2C_CR2_STOP);
}

/* ES0219 2.8.7: byte 254 is read late, so TCR is up and byte 255 is held back
 * until NBYTES is reloaded. One millis() call per wait: the BUSY wait, then one
 * per byte. */
static unsigned waits;
static void late_reader(void)
{
    waits++;
    if (waits <= 255u) {
        HW(I2C1->ISR) = I2C_ISR_RXNE;
    } else if (I2C1->CR2 & I2C_CR2_RELOAD) {
        HW(I2C1->ISR) = I2C_ISR_TCR;
    } else {
        HW(I2C1->ISR) = I2C_ISR_RXNE | I2C_ISR_TC | I2C_ISR_STOPF;
    }
}

int main(void)
{
    static const size_t lens[] = {1u, 255u, 256u, 300u, 510u, 511u};

    wlog_watch(&I2C1->CR2);
    for (unsigned i = 0; i < sizeof buf; i++) {
        buf[i] = (uint8_t)(i * 7u);
    }
    for (unsigned i = 0; i < sizeof lens / sizeof lens[0]; i++) {
        size_t len = lens[i];

        HW(I2C1->ISR) = I2C_ISR_TXIS | I2C_ISR_RXNE | I2C_ISR_TCR | I2C_ISR_TC | I2C_ISR_STOPF;
        wlog_clear();
        CHECK(i2c_write(I2C1, ADDR, buf, len) == FW_OK);
        check_cr2(len, false);
        CHECK(wlog_count(&I2C1->TXDR) == len);
        for (unsigned k = 0; k < len; k++) {
            CHECK(wlog_val(&I2C1->TXDR, k) == buf[k]);
        }

        HW(I2C1->ISR) = I2C_ISR_TXIS | I2C_ISR_RXNE | I2C_ISR_TCR | I2C_ISR_TC | I2C_ISR_STOPF;
        wlog_clear();
        CHECK(i2c_read(I2C1, ADDR, buf, len) == FW_OK);
        check_cr2(len, true);
    }

    HW(I2C1->ISR) = 0;
    wlog_clear();
    sim_hw = late_reader;
    CHECK(i2c_read(I2C1, ADDR, buf, 256u) == FW_OK);
    sim_hw = NULL;
    check_cr2(256u, true);
    return 0;
}

#else
int main(void)
{
    return 0;
}
#endif
