/* gpio_v2.c - MODER/OTYPER/OSPEEDR/PUPDR/AFR GPIO block.
 * Used by every STM32 family except F1 (which has CRL/CRH, see gpio_v1). */
#include "gpio.h"

/* OSPEEDR encoding of enum gpio_speed; a chip whose encoding differs (F0: 11 is
 * high, 01 is medium) defines this in chip.h. */
#ifndef CHIP_GPIO_SPEED
#define CHIP_GPIO_SPEED(s) (s)
#endif

void gpio_config(pin_t p, enum gpio_mode mode, enum gpio_otype otype, enum gpio_pull pull,
                 enum gpio_speed speed, unsigned af)
{
    GPIO_TypeDef *g = gpio_port(p);
    unsigned n = p & 15u;
    unsigned s2 = n * 2u;

    GPIO_CLK_ENABLE(p >> 4);

    if (mode == GPIO_AF) {
        unsigned s4 = (n & 7u) * 4u;
        g->AFR[n >> 3] = (g->AFR[n >> 3] & ~(0xFu << s4)) | ((af & 0xFu) << s4);
    }
    g->OTYPER = (g->OTYPER & ~(1u << n)) | ((uint32_t)otype << n);
    g->OSPEEDR = (g->OSPEEDR & ~(3u << s2)) | ((uint32_t)CHIP_GPIO_SPEED(speed) << s2);
    g->PUPDR = (g->PUPDR & ~(3u << s2)) | ((uint32_t)pull << s2);
    /* Mode last, so the pin never glitches through a half-configured state. */
    g->MODER = (g->MODER & ~(3u << s2)) | ((uint32_t)mode << s2);
}
