# TrustZone

On the L5 and G5, `./fw build --tz` produces two programs: a **secure** image
(`app/secure/`) that sets up the machine, and a **non-secure** image (`app/nonsecure/`) that it
starts. Enabling TrustZone on a chip changes its option bytes: read the
README before running `./fw provision-tz`.

## Who does what

| | Secure | Non-secure |
|---|---|---|
| `clock_init()` | yes | no |
| `pins_init()` | pins marked `S` | pins marked `NS` |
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
| `BOARD_SECURE_LED` | In `board.h`: the pin only the secure image drives |

```c
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
```
