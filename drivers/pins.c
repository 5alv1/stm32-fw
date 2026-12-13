/* pins.c - expands the board's BOARD_PINS table into configuration calls. */
#include "gpio.h"

/* Without TrustZone one image owns every pin; with it, each image configures
 * only the pins whose world column names it. */
#define OWNED(world) (FW_WORLD == FW_WORLD_ANY || FW_WORLD == FW_WORLD_##world)

#define FW_PIN_INIT(name, port, n, mode, otype, pull, speed, af, world)                          \
    if (OWNED(world)) {                                                                        \
        gpio_config(PIN_##name, GPIO_##mode, GPIO_##otype, GPIO_PULL_##pull, GPIO_SPEED_##speed, \
                    af);                                                                       \
    }

void pins_init(void)
{
    BOARD_PINS(FW_PIN_INIT)
}
