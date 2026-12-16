# Random numbers

`rng.h` reads the chip's true random number generator: the L552 and G564 have
one; the F030, G071 and F401RE don't.

| Function | Does |
|---|---|
| `rng_init()` | Starts the generator; needs `time_init()` first |
| `enum fw_status rng_read(void *buf, size_t len)` | Fills `buf` with random bytes |

```c
rng_init();
uint8_t nonce[12];
if (rng_read(nonce, sizeof nonce) != FW_OK) {
    /* nonce is all zeros: don't use it */
}
```

On the L552 the generator does not work in voltage range 2 (datasheet DS12737,
"modes overview"), where the chip starts and stays up to 26 MHz: `rng_init()`
is a build error unless `CFG_SYSCLK_HZ` is above 26 MHz. The hash unit has no
such restriction.

The kernel clock is HSI48, which `pwr_stop` leaves off; `rng_read` switches it
on again when needed, so there is nothing to do after Stop.

On a fault (SECS or CECS set, or a word read across a fault) `rng_read` returns
`FW_ERR_ENTROPY`, zeroes the buffer and restarts the generator for the next call,
resetting the conditioning up to four times while the seed error persists
(RM0438 28.3.7). A fault that already went away by itself (SEIS or CEIS with
SECS and CECS clear) is not an error: the flag is dropped and the call goes on
with the next word. With TrustZone, each image that uses it calls
`rng_init` itself.

`rng_init` sets the generator up with ST's values for NIST SP 800-90B (`chip.h`
says where each comes from): on the L552 those of `HAL_RNG_Init` (AN4230), on
the G564 the values the device header calls the NIST candidate certification
ones, which clock the noise source at 48 MHz / 32. This is not a certification
of your product, and the L552's setting ran (2026-12-15: 32768 bits, no health-test fault,
about half ones), but `RNG_HTCR` reads back 0 there, so that register's
values are unconfirmed. The G564's has not run.

## Useful macros

| Macro | Gives |
|---|---|
| `FW_RNG_VERSION` | Nonzero where there is a generator |
| `RNG_CLK_ENABLE()` | Starts HSI48 and clocks the generator; `rng_init` does it |
| `CHIP_RNG_CR` | The configuration written to `RNG->CR` |
