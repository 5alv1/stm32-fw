/* gpio_config() (drivers/gpio_v2.c): what reaches the speed register. */
#include "gpio.h"
#include "sim.h"

/* OSPEEDR of pin 3 */
static uint32_t speed_of(enum gpio_speed s)
{
    gpio_config(PIN(B, 3), GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, s, 0u);
    return (GPIOB->OSPEEDR >> 6) & 3u;
}

int main(void)
{
    CHECK(speed_of(GPIO_SPEED_LOW) == 0u);
    CHECK(speed_of(GPIO_SPEED_MED) == 1u);
#if defined(STM32F030x8)
    /* F0: 01 is medium, 10 is reserved, 11 is high. */
    CHECK(speed_of(GPIO_SPEED_HIGH) == 3u);
    CHECK(speed_of(GPIO_SPEED_VHIGH) == 3u);
#else
    CHECK(speed_of(GPIO_SPEED_HIGH) == 2u);
    CHECK(speed_of(GPIO_SPEED_VHIGH) == 3u);
#endif
    /* The neighbours are left alone. */
    HW(GPIOB->OSPEEDR) = 0xFFFFFFFFu;
    (void)speed_of(GPIO_SPEED_LOW);
    CHECK(GPIOB->OSPEEDR == ~(3u << 6));
    return 0;
}
