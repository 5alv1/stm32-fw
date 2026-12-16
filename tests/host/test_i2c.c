/* I2C bus timing (drivers/i2c_v*.h), checked against the limits it comes from. */
#include "i2c.h"
#include "sim.h"

#if FW_I2C_VERSION == 2
#include "wlog.h"

#define FIELD(t, name) (((t) & I2C_TIMINGR_##name##_Msk) >> I2C_TIMINGR_##name##_Pos)

static void check(uint32_t clk, uint32_t hz, uint32_t t)
{
    bool fast = hz > 100000u;
    double ns = 1e9 / clk;
    double tpresc = (FIELD(t, PRESC) + 1u) * ns;
    double low = (FIELD(t, SCLL) + 1u) * tpresc;
    double high = (FIELD(t, SCLH) + 1u) * tpresc;
    double hold = FIELD(t, SDADEL) * tpresc;

    CHECK(low >= (fast ? 1300 : 4700));
    CHECK(high >= (fast ? 600 : 4000));
    CHECK(low + high >= 1e9 / hz - 0.01);
    CHECK((FIELD(t, SCLDEL) + 1u) * tpresc >= (fast ? 400 : 1250) - 0.01);
    /* SDA outlasts a 300 ns fall of SCL (less the analog filter's 50 ns and
     * the 3 clocks of synchronisation), and is still valid in time. */
    CHECK(hold >= 300 - 50 - 3 * ns - 0.01);
    double latest = (fast ? 900 - 300 : 3450 - 1000) - 260 - 4 * ns;
    CHECK(hold <= (latest > 0 ? latest : 0));
}

#define CHECK_AT(clk, hz) check(clk, hz, I2C_TIMING(clk, hz))

static uint32_t probe_isr;

/* The block answers a START with these flags. */
static void probe_hw(void)
{
    if (I2C1->CR2 & I2C_CR2_START) {
        HW(I2C1->ISR) = probe_isr;
    }
}

int main(void)
{
#define BOTH(clk)              \
    CHECK_AT(clk, 100000u);    \
    CHECK_AT(clk, 400000u)
    BOTH(8000000u);
    BOTH(16000000u);
    BOTH(24000000u);
    BOTH(32000000u);
    BOTH(48000000u);
    BOTH(64000000u);
    BOTH(80000000u);
    BOTH(110000000u);
    BOTH(140000000u);
    CHECK_AT(8000000u, 10000u);
    CHECK_AT(64000000u, 200000u);

    i2c_init(I2C_I2C1, 400000u);
    CHECK(I2C1->TIMINGR == I2C_TIMING(I2C_I2C1_CLK_HZ, 400000u));
    CHECK(I2C1->CR1 & I2C_CR1_PE);

    /* Address probe (zero length): AUTOEND, and STOPF ends it. */
    probe_isr = I2C_ISR_STOPF;
    sim_hw = probe_hw;
    CHECK(i2c_write(I2C1, 0x48, NULL, 0) == FW_OK);
    CHECK(I2C1->CR2 == ((0x48u << 1) | I2C_CR2_AUTOEND | I2C_CR2_START));
    CHECK(I2C1->ICR == I2C_ICR_STOPCF);
    /* A NACK comes with the STOP, and both are cleared. */
    probe_isr = I2C_ISR_NACKF | I2C_ISR_STOPF;
    CHECK(i2c_write(I2C1, 0x49, NULL, 0) == FW_ERR_NACK);
    CHECK(I2C1->ICR == (I2C_ICR_NACKCF | I2C_ICR_STOPCF));
    probe_isr = I2C_ISR_ARLO;
    CHECK(i2c_write(I2C1, 0x49, NULL, 0) == FW_ERR_BUS);
    /* BERR is spurious in master mode (errata): cleared, and the transfer goes
     * on to its STOPF. */
    wlog_watch(&I2C1->ICR);
    wlog_clear();
    probe_isr = I2C_ISR_BERR | I2C_ISR_STOPF;
    CHECK(i2c_write(I2C1, 0x48, NULL, 0) == FW_OK);
    CHECK(wlog_count(&I2C1->ICR) == 2u);
    CHECK(wlog_val(&I2C1->ICR, 0) == I2C_ICR_BERRCF && wlog_val(&I2C1->ICR, 1) == I2C_ICR_STOPCF);
    mprotect((void *)((uintptr_t)I2C1 & ~0xFFFul), 0x1000, PROT_READ | PROT_WRITE);
    /* A real write is not an AUTOEND transfer: the STOP is requested after TC. */
    probe_isr = I2C_ISR_TXIS | I2C_ISR_TC | I2C_ISR_STOPF;
    CHECK(i2c_write(I2C1, 0x48, "x", 1u) == FW_OK);
    CHECK(I2C1->CR2 & I2C_CR2_STOP);
    CHECK(!(I2C1->CR2 & I2C_CR2_AUTOEND));
    sim_hw = NULL;
    return 0;
}

#else

static uint32_t next_sr1;

static void bus(void)
{
    HW(I2C1->SR1) = next_sr1;
    next_sr1 &= ~I2C_SR1_BERR; /* raised once */
}

int main(void)
{
    i2c_init(I2C_I2C1, 400000u);
    CHECK(I2C1->CR1 & I2C_CR1_PE);
    /* BERR is spurious in master mode (errata): the probe succeeds. */
    HW(I2C1->SR2) = 0;
    sim_hw = bus;
    next_sr1 = I2C_SR1_SB | I2C_SR1_ADDR | I2C_SR1_BERR;
    CHECK(i2c_write(I2C1, 0x48, NULL, 0) == FW_OK);
    next_sr1 = I2C_SR1_ARLO;
    CHECK(i2c_write(I2C1, 0x48, NULL, 0) == FW_ERR_BUS);
    sim_hw = NULL;
    return 0;
}

#endif
