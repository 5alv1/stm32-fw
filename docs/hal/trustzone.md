# TrustZone

On the L5 and G5, `./fw build --tz` produces two programs: a **secure** image
(`app/secure/`) that sets up the machine, and a **non-secure** image (`app/nonsecure/`) that it
starts. Enabling TrustZone on a chip changes its option bytes: read the
README before running `./fw provision-tz`.

## Who does what

| | Secure | Non-secure |
|---|---|---|
| `clock_init()` | yes | no |
| `pins_init()` | AF pins marked `S` | AF pins marked `NS` |
| Pin ownership | every pin starts secure | only pins in `BOARD_PINS` as `NS` or in `CFG_TZ_NS_PINS`; others ignore writes |
| `time_init()` | own tick | own tick |
| Interrupts | all by default | those in `BOARD_TZ_NS_IRQS` and `CFG_TZ_NS_IRQS` |
| Libraries | those with `world=secure` in `fw.libs` | the others (the default) |

Every interrupt starts out secure, and the application cannot enable a secure
one. List those it handles in `app/config.h` (`board.h` uses
`BOARD_TZ_NS_IRQS` for the board's own, the console):

```c
#define CFG_TZ_NS_IRQS(X) X(TIM3_IRQn) X(EXTI13_IRQn) X(DMA1_Channel1_IRQn)
```

In the application, `timer_start`, `uart_rx_start`, `spi_irq_enable` and `console_init` stop the
build when their interrupt is missing. So do `gpio_irq_enable` and
`dma_on_event` when the pin or route is a constant at the call (a `BOARD_PINS`
name, a `*_DMA` macro). Not checked, so that the handler silently never runs: a
pin or route in a variable or passed through your own function, and your own
`NVIC_EnableIRQ`. Define the list in `config.h` or `board.h` only: the secure
image has to see it.

## Secure peripherals (`tz_periph.h`)

Peripherals reset to non-secure, so the application can use every one. To keep
one for the secure image, list its driver stem in `board.h`
(`BOARD_TZ_S_PERIPHS`) or `app/config.h` (`CFG_TZ_S_PERIPHS`), like the
interrupts above:

```c
#define CFG_TZ_S_PERIPHS(X) X(UART_USART2) X(SPI_SPI2) X(PERIPH_RNG)
```

- The secure image sets the unit's TZSC bit (`<stem>_TZSEC` in `chip.h`).
  Non-secure accesses to it then fail.
- The non-secure build stops, naming the problem, when the application
  initialises a listed peripheral: `uart_init`, `console_init`, `spi_init`,
  `spi_target_init`, `i2c_init`, `adc_init`, `dac_init`, `i2s_init`, `timer_start`
  and the timer trigger and PWM calls. A list written in an application source
  instead of `board.h` or `config.h` is refused, as for the interrupts.
- Stems are those of the drivers: `UART_*`, `SPI_*`, `I2C_*`, `TIM_*`, `ADC_*`,
  `DAC_*`, `I2S_*`. For the units that have none: `PERIPH_RNG`, `PERIPH_HASH`,
  `PERIPH_CRC`, `PERIPH_IWDG`, `PERIPH_USB` and, on the G5, `PERIPH_AES`. Their
  functions (`rng_read`, `hash_*`, ...) are not checked at build time: the
  non-secure access fails when it runs.

The list does **not** secure the rest of what a peripheral touches. Do these
too, in the same places:

| What | How |
|---|---|
| Its pins | mark them `S` in `BOARD_PINS` (the pin attribute only guards the GPIO registers, not the peripheral's) |
| Its interrupt | leave it out of `BOARD_TZ_NS_IRQS` and `CFG_TZ_NS_IRQS` |
| Its DMA channel | keep the transfers in the secure image (a GPDMA/DMA channel has its own attribute, not set by the template) |
| Its clock | RCC resets non-secure and the template leaves it so: the application can still gate a secure peripheral's clock |

Not run on hardware yet: that a non-secure access to a listed peripheral fails,
and what the fault looks like.

Code that must be built differently can test `FW_WORLD` against `FW_WORLD_S`,
`FW_WORLD_NS` and `FW_WORLD_ANY` (no TrustZone).

## Secure functions (`nsc_api.h`)

The application calls into the secure image through gateway functions:

| Function | Does |
|---|---|
| `void s_led_toggle(void)` | Toggles the secure-only LED, if the board has one |
| `uint32_t s_call_count(void)` | Number of `s_led_toggle` calls |

To add one, declare it in `include/nsc_api.h` and define it in `app/secure/nsc.c`
with `__attribute__((cmse_nonsecure_entry))`. Treat every argument as untrusted:
check pointers with `cmse_check_address_range()` before using them.

## Partitioning (`tz.h`)

Used by the secure image only.

| Function | Does |
|---|---|
| `tz_init()` | Splits flash, RAM, pins and interrupts for the family |
| `tz_start_nonsecure()` | Jumps to the application; does not return |

After an illegal access, `tz_fault_sfsr` and `tz_fault_sfar` hold the fault
status and address.

## Useful macros

| Macro | Gives |
|---|---|
| `FW_WORLD` | `FW_WORLD_ANY`, `FW_WORLD_S` or `FW_WORLD_NS` |
| `FW_TZ` | 1 in a TrustZone build, else 0 |
| `BOARD_TZ_NS_IRQS(X)` | In `board.h`: interrupts handed to the application |
| `CFG_TZ_NS_IRQS(X)` | In `config.h`: more of them, for this application |
| `CFG_TZ_NS_PINS(X)` | In `config.h`: pins handed to the application without being in `BOARD_PINS`, e.g. `X(B, 8)`; not configured |
| `BOARD_TZ_S_PERIPHS(X)` | In `board.h`: peripherals only the secure image may use |
| `CFG_TZ_S_PERIPHS(X)` | In `config.h`: more of them, for this application |
| `BOARD_SECURE_LED` | In `board.h`: the pin only the secure image drives |

```c
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
```
