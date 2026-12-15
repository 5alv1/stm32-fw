/* gpio_config() alternate-function field (drivers/gpio_v2.c): every pin of a
 * port lands in the right AFRL/AFRH nibble and leaves the others alone. */
#include "gpio.h"
#include "sim.h"

int main(void)
{
    for (unsigned n = 0; n < 16u; n++) {
        const uint32_t fill = 0x5A3C96E1u;
        unsigned af = (n * 5u + 9u) & 15u;
        HW(GPIOB->AFR[0]) = fill;
        HW(GPIOB->AFR[1]) = ~fill;
        uint64_t want = ((uint64_t)(uint32_t)~fill << 32) | fill;
        want = (want & ~((uint64_t)0xFu << (n * 4u))) | ((uint64_t)af << (n * 4u));

        gpio_config(PIN(B, n), GPIO_AF, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, af);
        CHECK(GPIOB->AFR[0] == (uint32_t)want);
        CHECK(GPIOB->AFR[1] == (uint32_t)(want >> 32));
        CHECK(((GPIOB->MODER >> (n * 2u)) & 3u) == (uint32_t)GPIO_AF);
    }
    /* Not an AF pin: AFR is not touched. */
    HW(GPIOB->AFR[0]) = 0x12345678u;
    HW(GPIOB->AFR[1]) = 0x9ABCDEF0u;
    gpio_config(PIN(B, 12), GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 7u);
    CHECK(GPIOB->AFR[0] == 0x12345678u && GPIOB->AFR[1] == 0x9ABCDEF0u);
    return 0;
}
