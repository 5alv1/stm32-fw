/* i2c_bus_recover() (drivers/i2c_common.inc): the pulses it makes and what it
 * leaves behind. IDR stands for the lines; sim_hw runs once per SCL release
 * (the wait for SCL), which is where the simulated device lets go of SDA. */
#include "i2c.h"
#include "sim.h"
#include "wlog.h"

#define SCL PIN(B, 6)
#define SDA PIN(B, 7)

static unsigned releases, free_after;
static bool scl_stuck;

static void lines(void)
{
    releases++;
    HW(GPIOB->IDR) = (scl_stuck ? 0u : 1u << 6) | (releases > free_after ? 1u << 7 : 0u);
}

static enum fw_status run(unsigned after)
{
    releases = 0;
    free_after = after;
    HW(GPIOB->IDR) = 0;
    wlog_clear();
    return i2c_bus_recover(SCL, SDA);
}

/* Times the pin was driven low. */
static unsigned lows(unsigned pin)
{
    unsigned n = 0;
    for (unsigned k = 0; k < wlog_count(&GPIOB->BSRR); k++) {
        n += wlog_val(&GPIOB->BSRR, k) == 1u << (pin + 16u);
    }
    return n;
}

int main(void)
{
    gpio_config(SCL, GPIO_AF, GPIO_OD, GPIO_PULL_UP, GPIO_SPEED_LOW, 4u);
    gpio_config(SDA, GPIO_AF, GPIO_OD, GPIO_PULL_UP, GPIO_SPEED_LOW, 4u);
    uint32_t moder = GPIOB->MODER, afr = GPIOB->AFR[0];
    sim_hw = lines;
    wlog_watch(&GPIOB->BSRR);

    /* A free bus: only the STOP, SDA low while SCL is low. */
    CHECK(run(0u) == FW_OK);
    CHECK(lows(6) == 1u && lows(7) == 1u);
    CHECK(wlog_val(&GPIOB->BSRR, 2) == 1u << 6);         /* SCL released */
    CHECK(wlog_val(&GPIOB->BSRR, 3) == 1u << (6 + 16));  /* SCL low */
    CHECK(wlog_val(&GPIOB->BSRR, 4) == 1u << (7 + 16));  /* SDA low */
    CHECK(wlog_val(&GPIOB->BSRR, 5) == 1u << 6);         /* SCL high */
    CHECK(wlog_val(&GPIOB->BSRR, 6) == 1u << 7);         /* SDA high: STOP */

    /* SDA held for 3 pulses: those, then the STOP. */
    CHECK(run(3u) == FW_OK);
    CHECK(lows(6) == 4u && lows(7) == 1u);

    /* SDA never free: gives up, without pulling SDA. */
    CHECK(run(1000u) == FW_ERR_TIMEOUT);
    CHECK(lows(6) == 18u && lows(7) == 0u);
    CHECK(GPIOB->MODER == moder);

    /* SCL held low: no pulses at all. */
    scl_stuck = true;
    CHECK(run(0u) == FW_ERR_TIMEOUT);
    CHECK(lows(6) == 0u);
    scl_stuck = false;

    CHECK(GPIOB->MODER == moder && GPIOB->AFR[0] == afr);
    CHECK((GPIOB->OTYPER & (3u << 6)) == (3u << 6));

    /* i2c_init with the pins recovers first. */
    releases = 0;
    free_after = 0;
    wlog_clear();
    i2c_init(I2C_I2C1, 100000u, SCL, SDA);
    CHECK(lows(6) == 1u);
    CHECK(I2C1->CR1 & I2C_CR1_PE);
    return 0;
}
