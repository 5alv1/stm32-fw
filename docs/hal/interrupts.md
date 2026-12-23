# Interrupts

## Pin interrupts (`gpio_irq.h`)

```c
enum gpio_edge { GPIO_EDGE_RISING = 1, GPIO_EDGE_FALLING = 2, GPIO_EDGE_BOTH = 3 };
typedef void (*gpio_irq_fn)(unsigned line);

void gpio_irq_enable(pin_t p, enum gpio_edge edge, uint32_t priority);   /* [, handler] */
void gpio_irq_attach(pin_t p, enum gpio_edge edge, uint32_t priority, gpio_irq_fn handler);
void gpio_irq_disable(pin_t p);
void gpio_irq_handler(unsigned line);                                    /* yours, optional */
```

Configure the pin first (normally through `BOARD_PINS`), then enable it, with
your own handler as the last argument:

```c
static void on_button(unsigned line)
{
    (void)line;
    pin_toggle(PIN_LED);
}

/* PIN_LED and PIN_BUTTON are not configured by pins_init(): */
gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
gpio_config(PIN_BUTTON, GPIO_IN, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 2u, on_button);
```

`gpio_irq_attach` is the function behind the four-argument form. Without a
handler (or with `NULL`), the line calls `gpio_irq_handler(line)`, which does
nothing unless you define it.

- There is one **line per pin number**: PA5 and PC5 share line 5, so only one of
  them can be a source at a time. The last enable wins.
- `line` is that number, 0 to 15. One handler can serve several pins.
- The driver clears the pending flag before calling you.
- Attaching a line that is already enabled masks it while the pin mux and the
  edges change, clears the pending flag and unmasks it, so the edge the change
  itself can cause does not call the new handler.
- `gpio_irq_disable` masks the line. Its handler is not called from then on,
  even when another line on the same interrupt fires, and enabling it again
  forgets any edge seen in between.
- There is no debouncing: a mechanical button can fire several times.

## Timer interrupts

`timer_start` takes a handler in the same way, see [Timers and PWM](timer.md).

## UART receive

`uart_rx_start` buffers incoming bytes from the interrupt, see
[UART](uart.md#interrupt-driven-receive).

## Priorities

A **lower number is more urgent**. A handler is interrupted only by one with a
lower number.

| Family | Levels |
|---|---|
| F0, G0 | 0..3 |
| L5 | 0..7 |
| F4, G5 | 0..15 |

The console uses 1 and SysTick 3 by default.

## Writing handlers

- Keep them short: set a flag, do the work in the main loop.
- Declare shared variables `volatile`, and protect multi-step updates.
- Do not call blocking functions (see [Timeouts](basics.md#timeouts)).

```c
static volatile bool pressed;

static void on_button(unsigned line)
{
    (void)line;
    pressed = true;
}
```

## Debugging a hang

An enabled interrupt that nobody handles ends in `Default_Handler`, which loops
forever. In the debugger, `fw_unhandled_irq` holds its IRQ number (negative for
core exceptions). A misspelled handler name is the usual cause.

With TrustZone, also list the interrupt in `CFG_TZ_NS_IRQS`, see
[TrustZone](trustzone.md).

## Useful macros

| Name | Does |
|---|---|
| `EXTI_LINE_IRQN(line)` | Interrupt number that serves a pin line on this chip |
| `__NVIC_PRIO_BITS` | Number of priority bits: levels go from 0 to `(1 << bits) - 1` |
| `__disable_irq()`, `__enable_irq()` | From CMSIS: mask and unmask all interrupts |
| `__get_PRIMASK()`, `__set_PRIMASK(v)` | Save and restore that mask |

To protect data shared with a handler, restore the previous state rather than
always re-enabling:

```c
uint32_t primask = __get_PRIMASK();
__disable_irq();
/* update the shared data */
__set_PRIMASK(primask);
```
