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
| Interrupts | all by default | those in `BOARD_TZ_NS_IRQS` |
| Libraries | no | yes |

To handle a pin or timer interrupt in the application, list it in `board.h`:

```c
#define BOARD_TZ_NS_IRQS(X) X(LPUART1_IRQn) X(TIM3_IRQn)
```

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
| `BOARD_SECURE_LED` | In `board.h`: the pin only the secure image drives |

```c
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
```
