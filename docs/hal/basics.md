# Basics

## Headers

Include the header of what you use (`gpio.h`, `spi.h`, ...). Each one brings in
`fw.h`: the device's CMSIS header, your `app/config.h`, the board's `board.h`
and the chip family's `chip.h`.

## Instance stems and register pointers

Peripherals are named in two ways:

| Form | Example | Used by |
|---|---|---|
| **Stem** `<PERIPH>_<INSTANCE>` | `SPI_SPI1`, `UART_LPUART1` | the `*_init` calls and `timer_start` |
| **Register pointer** (CMSIS) | `SPI1`, `LPUART1` | every other call |

```c
spi_init(SPI_SPI1, 1000000u, 0);            /* stem: clock enable, dividers */
spi_transfer(SPI1, tx, rx, sizeof tx);      /* register pointer: the handle */
```

The register pointer is the whole handle: there are no handle structures and no
driver state to keep alive.

The stem lets the compiler find the instance's clock enable and clock frequency
in `chip.h`. That is why speeds (`baud`, `max_hz`, `hz`, ...) must be
**constants**: dividers are computed and checked during the build, and an
unreachable value is a build error, not a misbehaving board.

`chip.h` lists only the common instances of each family. To use another one,
add its `_REG`, `_CLK_ENABLE()` and `_CLK_HZ` lines there (timers also need
`_IRQN`, `_ISR` and an entry in `TIM_VECTORS`).

## Result codes: `enum fw_status`

Declared in `status.h`.

| Value | Meaning |
|---|---|
| `FW_OK` (0) | Done |
| `FW_ERR_TIMEOUT` | A hardware flag never changed |
| `FW_ERR_NACK` | I2C only: nobody acknowledged |
| `FW_ERR_BUS` | I2C only: bus error or lost arbitration |

```c
if (i2c_write(I2C1, 0x50, buf, sizeof buf) != FW_OK) {
    /* handle it */
}
```

## Timeouts

Blocking calls give up after `CFG_IO_TIMEOUT_MS` (100 ms) without progress. The
limit applies to each step (for example each byte), not to the whole transfer.

Timeouts count SysTick ticks, so:

- call `time_init()` before any blocking driver call;
- avoid blocking calls in interrupt handlers. If SysTick cannot preempt the
  handler, time stands still and a stuck flag hangs forever. SysTick has
  priority 3, so only a handler with a priority **number above 3** is safe.
  F0 and G0 have no such number (0 to 3), so never block in a handler there.

## Waiting on your own registers

`status.h` also offers the helpers the drivers use:

```c
enum fw_status fw_wait_set(const volatile uint32_t *reg, uint32_t mask);    /* any bit set */
enum fw_status fw_wait_clear(const volatile uint32_t *reg, uint32_t mask);  /* all bits clear */
void fw_delay_us(uint32_t us);                                              /* at least us */
```

`fw_delay_us` is a busy loop that runs longer than asked. It is meant for short
analog start-up times, not for accurate timing.

## Settings

Override in `app/config.h`, or for one build with
`make EXTRA_CFLAGS=-DCFG_IO_TIMEOUT_MS=500u`.

| Name | Default | Meaning |
|---|---|---|
| `CFG_CLK_SRC` | board's | `CLK_SRC_HSI`, `CLK_SRC_HSE` or `CLK_SRC_MSI`, where the chip has it |
| `CFG_SYSCLK_HZ` | board's | Core clock |
| `CFG_CONSOLE_BAUD` | `115200u` | Console speed |
| `CFG_CONSOLE_RX_BUF` | `64u` | Console receive buffer, a power of two |
| `CFG_IO_TIMEOUT_MS` | `100u` | Driver timeout |
| `CFG_ADC_SMP` | `7u` | ADC sampling time code, 0 to 7 |
| `CFG_TICK_HZ` | `1000u` | SysTick rate, see [Clock and time](time.md) |
| `CFG_IRQ_PRIO_CONSOLE` | `1u` | Console receive interrupt |
| `CFG_IRQ_PRIO_SYSTICK` | `3u` | SysTick interrupt |
