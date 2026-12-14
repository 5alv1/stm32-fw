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

On a fault `rng_read` returns `FW_ERR_ENTROPY`, zeroes the buffer and restarts
the generator for the next call. The generator keeps its reset configuration,
which is not the one ST's certification reports were made with. With TrustZone,
each image that uses it calls `rng_init` itself.

## Useful macros

| Macro | Gives |
|---|---|
| `FW_RNG_VERSION` | Nonzero where there is a generator |
| `RNG_CLK_ENABLE()` | Starts HSI48 and clocks the generator; `rng_init` does it |
