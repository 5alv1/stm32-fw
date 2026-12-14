/* I2C bus timing (drivers/i2c_v*.h), checked against the limits it comes from. */
#include "i2c.h"
#include "sim.h"

#if FW_I2C_VERSION == 2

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
    return 0;
}

#else

int main(void)
{
    i2c_init(I2C_I2C1, 400000u);
    CHECK(I2C1->CR1 & I2C_CR1_PE);
    return 0;
}

#endif
