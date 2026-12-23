# Clock and time

## Clock tree (`clock.h`)

```c
void clock_init(void);
```

Brings the chip to `CFG_SYSCLK_HZ` from `CFG_CLK_SRC`. Call it first, before any
peripheral is set up. In a TrustZone build only the secure image calls it.
It may be called again: if the PLL already drives the system it first switches
to the HSI.

CMSIS's `SystemCoreClock` follows it. In a TrustZone non-secure image the
variable starts at `HCLK_HZ`, since the secure image has set the clocks up.

The resulting frequencies are compile-time constants you can use directly:

| Constant | Clock |
|---|---|
| `SYSCLK_HZ`, `HCLK_HZ` | Core and AHB |
| `APB1_HZ`, `APB2_HZ` (`APB3_HZ` on G5) | Peripheral buses |
| `APB1_TIM_HZ`, `APB2_TIM_HZ` | Timers on those buses |

A frequency the chip cannot produce stops the build. The boards default to a
moderate speed; the owner's two Cortex-M33 boards can go to their maximum:

```sh
make BOARD=nucleo_l552ze_q EXTRA_CFLAGS=-DCFG_SYSCLK_HZ=110000000u
make BOARD=nucleo_g564re EXTRA_CFLAGS="-DCFG_CLK_SRC=CLK_SRC_HSE -DCFG_SYSCLK_HZ=280000000u"
```

`clock_init` sets the voltage range, flash wait states and bus dividers to
match. `CFG_PLL_M` and, on G5, `CFG_PLL_P` override the PLL dividers. Neither
speed has been tried on a board yet.

`CFG_PLL_R` (L5) and `CFG_PLL_P` (F4) must be 2, 4, 6 or 8, or the build stops.

With `CFG_CLK_SRC=CLK_SRC_HSE`, `clock_init` waits for `HSERDY` without a time
limit: a missing crystal, or on a Nucleo a missing ST-LINK MCO connection
(solder bridges), hangs the board silently before the first byte is printed.
There is no fallback, because every constant assumes the requested clock.

### Board hook

```c
void board_early_init(void);
```

Runs before the clocks are touched. The default does nothing; a board defines it
in `board.c` when something must happen first (the L552 Nucleo enables the
supply of port G there).

## Milliseconds (`fw_time.h`)

| Function | Does |
|---|---|
| `void time_init(void)` | Starts SysTick |
| `uint32_t millis(void)` | Milliseconds since `time_init()` |
| `void delay_ms(uint32_t ms)` | Sleeps (`WFI`) for at least `ms` milliseconds; `0` returns at once |

`millis()` wraps after about 49 days. Compare **differences**, which stay
correct across the wrap:

```c
gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
uint32_t last = millis();
for (;;) {
    if (millis() - last >= 500u) {
        last += 500u;
        pin_toggle(PIN_LED);
    }
    /* other work */
}
```

`delay_ms(n)` never returns early: the call usually starts part-way through a
tick, so it waits for one more tick than `n` asks for (as ST's `HAL_Delay`
does) and takes up to `n` plus one tick (1 ms at the default `CFG_TICK_HZ`).

Do not call `delay_ms` from an interrupt handler (see
[Timeouts](basics.md#timeouts)).

`CFG_TICK_HZ` must divide 1000 exactly (1000, 500, 100, ...), because `millis()`
counts whole milliseconds per tick; any other value stops the build.

## Useful macros

All frequencies are constants, usable in `FW_STATIC_ASSERT` and other constant
expressions.

| Macro | Gives |
|---|---|
| `SYSCLK_HZ`, `HCLK_HZ` | Core and AHB clock |
| `APB1_HZ`, `APB2_HZ`, `APB1_TIM_HZ`, `APB2_TIM_HZ` | Buses and their timers |
| `<stem>_CLK_HZ` | Clock of one peripheral, e.g. `TIM_TIM3_CLK_HZ` |
| `CHIP_HSI_HZ`, `CHIP_LSI_HZ` | Internal oscillators |
| `__WFI()` | From CMSIS: sleep until an interrupt |

```c
FW_STATIC_ASSERT(HCLK_HZ >= 32000000u, "this code needs at least 32 MHz");
```
