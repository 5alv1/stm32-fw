# GPIO

Header: `gpio.h`.

## The pin table

A board declares its pins once, in `boards/<name>/board.h`:

```c
#define BOARD_PINS(X)                                  \
    X(LED,    A, 5,  OUT, PP, NONE, LOW,  0, NS)       \
    X(BUTTON, C, 13, IN,  PP, NONE, LOW,  0, NS)       \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 7, NS)
```

| Column | Values |
|---|---|
| name | becomes `PIN_<name>` |
| port, pin | `A`..`I`, 0..15 |
| mode | `IN`, `OUT`, `AF`, `ANALOG` |
| output type | `PP` push-pull, `OD` open drain |
| pull | `NONE`, `UP`, `DOWN` |
| speed | `LOW`, `MED`, `HIGH`, `VHIGH` |
| AF | alternate function number (datasheet), used in `AF` mode |
| world | `S` secure or `NS` non-secure; only matters with TrustZone |

`pins_init()` configures the `AF` pins of the table that belong to the running
image: a console or bus cannot work without them. `IN`, `OUT` and `ANALOG` pins
(LEDs, buttons) are only named, and have no default: call `gpio_config()`
yourself, for example `gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE,
GPIO_SPEED_LOW, 0)`. Their mode columns in the table are then documentation, and
can be left as they are.

**Initial level of an output.** `gpio_config()` only sets the mode, so an `OUT`
pin is driven low from that moment (ODR is 0 after reset) until the application
writes it. A pin that has to be high (an active-low chip select, reset or
enable) glitches low in between. Set ODR before the pin becomes an output:

```c
PIN_DEFINE(CS, B, 6); /* with TrustZone also: CFG_TZ_NS_PINS(X) X(B, 6) in config.h */
gpio_config(PIN_CS, GPIO_IN, GPIO_PP, GPIO_PULL_UP, GPIO_SPEED_LOW, 0); /* clock on, pulled up */
pin_write(PIN_CS, true);                                                /* ODR = 1 */
gpio_config(PIN_CS, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
```

The line still floats from reset until then; only an external pull resistor
covers that time.

## Types

`pin_t` is one byte: port index in the high half, pin number in the low half.
Besides the `PIN_<name>` constants you can build one with `PIN(B, 3)`.

## Naming a pin outside the table

```c
PIN_DEFINE(SENSOR_EN, B, 5);   /* gives PIN_SENSOR_EN */

gpio_config(PIN_SENSOR_EN, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
pin_write(PIN_SENSOR_EN, true);
```

`PIN_DEFINE` only names the pin: `pins_init()` does not configure it. Reusing a
name that is already in `BOARD_PINS` is a build error. With TrustZone, the
application can only use pins listed as `NS` in the table, so put them there
instead.

```c
enum gpio_mode  { GPIO_IN, GPIO_OUT, GPIO_AF, GPIO_ANALOG };
enum gpio_otype { GPIO_PP, GPIO_OD };
enum gpio_pull  { GPIO_PULL_NONE, GPIO_PULL_UP, GPIO_PULL_DOWN };
enum gpio_speed { GPIO_SPEED_LOW, GPIO_SPEED_MED, GPIO_SPEED_HIGH, GPIO_SPEED_VHIGH };
```

## Functions

| Function | Does |
|---|---|
| `void pins_init(void)` | Configures the table's AF pins |
| `void pin_write(pin_t p, bool high)` | Sets the output; atomic |
| `bool pin_read(pin_t p)` | Reads the input level |
| `void pin_toggle(pin_t p)` | Inverts the output |
| `void gpio_config(pin_t p, mode, otype, pull, speed, unsigned af)` | Configures one pin at run time; enables the port clock |
| `GPIO_TypeDef *gpio_port(pin_t p)` | The pin's port registers |

```c
gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
gpio_config(PIN_BUTTON, GPIO_IN, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
pin_write(PIN_LED, true);
if (!pin_read(PIN_BUTTON)) {
    pin_toggle(PIN_LED);
}
gpio_config(PIN(B, 3), GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
```

Pin interrupts are on the [Interrupts](interrupts.md) page.

## Useful macros

| Macro | Gives |
|---|---|
| `PIN_DEFINE(name, port, n)` | Declares the constant `PIN_<name>` |
| `PIN(port, n)` | A `pin_t`: `PIN(B, 5)` is PB5 |
| `PIN_<name>` | The pin called `<name>` in `BOARD_PINS` (a constant, not a macro) |
