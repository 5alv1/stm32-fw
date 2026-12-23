/* gpio.h - pins as small integers, configured from the board's pin table.
 *
 * boards/<name>/board.h declares every pin once:
 *
 *   #define BOARD_PINS(X) \
 *       X(LED,    A, 5, OUT, PP, NONE, LOW,  0, NS) \
 *       X(CON_TX, A, 2, AF,  PP, NONE, HIGH, 7, NS)
 *          name  port pin mode otype pull speed af world
 *
 * That table expands into PIN_LED, PIN_CON_TX constants (below) and into
 * pins_init(), which configures the AF pins owned by the image being built.
 * IN, OUT and ANALOG pins are only named: call gpio_config() for them.
 * The world column only matters with TrustZone (S = secure, NS = non-secure).
 */
#ifndef FW_GPIO_H
#define FW_GPIO_H

#include "fw.h"

typedef uint8_t pin_t; /* (port index << 4) | pin number */

#define GPIO_PORT_IDX_A 0
#define GPIO_PORT_IDX_B 1
#define GPIO_PORT_IDX_C 2
#define GPIO_PORT_IDX_D 3
#define GPIO_PORT_IDX_E 4
#define GPIO_PORT_IDX_F 5
#define GPIO_PORT_IDX_G 6
#define GPIO_PORT_IDX_H 7
#define GPIO_PORT_IDX_I 8

#define PIN(port, n) ((pin_t)((GPIO_PORT_IDX_##port << 4) | (n)))

/* TrustZone: pins the non-secure image uses without them being in BOARD_PINS.
 * With TZEN=1 every pin starts secure, and a non-secure write to one is ignored.
 * The secure image hands over what is listed here, and configures nothing:
 * the non-secure code calls gpio_config() itself.
 *   #define CFG_TZ_NS_PINS(X) X(B, 8) X(D, 3)
 * (BOARD_PINS entries marked NS are released too, and also configured.) */
#ifndef CFG_TZ_NS_PINS
#define CFG_TZ_NS_PINS(X)
#endif

/* Name a pin that is not in BOARD_PINS:  PIN_DEFINE(SENSOR_EN, B, 5);
 * gives the constant PIN_SENSOR_EN. It only names the pin: configure it with
 * gpio_config(). */
#define PIN_DEFINE(name, port, n)                                     \
    FW_STATIC_ASSERT((unsigned)(n) <= 15u, "pin number is 0..15");    \
    enum { PIN_##name = PIN(port, n) }

enum gpio_mode { GPIO_IN, GPIO_OUT, GPIO_AF, GPIO_ANALOG };
enum gpio_otype { GPIO_PP, GPIO_OD };
enum gpio_pull { GPIO_PULL_NONE, GPIO_PULL_UP, GPIO_PULL_DOWN };
enum gpio_speed { GPIO_SPEED_LOW, GPIO_SPEED_MED, GPIO_SPEED_HIGH, GPIO_SPEED_VHIGH };

#define FW_PIN_ENUM(name, port, n, ...) PIN_##name = PIN(port, n),
enum board_pin { BOARD_PINS(FW_PIN_ENUM) };
#undef FW_PIN_ENUM

/* Ports are evenly spaced on every family with the MODER-style GPIO block. */
#define GPIO_PORT_STRIDE ((uintptr_t)GPIOB - (uintptr_t)GPIOA)

static inline GPIO_TypeDef *gpio_port(pin_t p)
{
    return (GPIO_TypeDef *)((uintptr_t)GPIOA + (uintptr_t)(p >> 4) * GPIO_PORT_STRIDE);
}

static inline void pin_write(pin_t p, bool high)
{
    gpio_port(p)->BSRR = high ? (1u << (p & 15u)) : (1u << ((p & 15u) + 16u));
}

static inline bool pin_read(pin_t p)
{
    return (gpio_port(p)->IDR >> (p & 15u)) & 1u;
}

static inline void pin_toggle(pin_t p)
{
    pin_write(p, !((gpio_port(p)->ODR >> (p & 15u)) & 1u));
}

void gpio_config(pin_t p, enum gpio_mode mode, enum gpio_otype otype, enum gpio_pull pull,
                 enum gpio_speed speed, unsigned af);

/* Configure every AF pin in BOARD_PINS that belongs to this image. Other pins
 * are left as reset: use gpio_config(). */
void pins_init(void);

#endif
