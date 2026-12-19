# I2S

Header: `i2s.h`. Digital audio on the SPI/I2S peripheral, Philips, MSB- and
LSB-justified, as master or target, transmit or receive, always on DMA.

Only some chips have it:

| Board | Instance | Notes |
|---|---|---|
| NUCLEO-F401RE | `I2S_I2S2` (SPI2) | Clock from PLLI2S, set up by `i2s_init` |
| NUCLEO-G071RB | `I2S_I2S1` (SPI1) | Kernel clock is SYSCLK |
| NUCLEO-G564RE | `I2S_I2S1`, `I2S_I2S2` | Kernel clock is the bus clock |
| NUCLEO-F030R8, NUCLEO-L552ZE-Q | none | Including `i2s.h` is a build error (the L5 has SAI instead) |

## `i2s_init(stem, mode, standard, format, rate_hz)`

```c
i2s_init(I2S_I2S2, I2S_MASTER_TX, I2S_PHILIPS, I2S_16, 48000u);
```

| Argument | Values |
|---|---|
| `mode` | `I2S_MASTER_TX`, `I2S_MASTER_RX`, `I2S_SLAVE_TX`, `I2S_SLAVE_RX`, plus `I2S_MCLK_OUT` (master: master clock output, 256 x the rate) and `I2S_CK_HIGH` (SCK idles high) |
| `standard` | `I2S_PHILIPS`, `I2S_MSB`, `I2S_LSB` |
| `format` | `I2S_16` (16 bits in a 16-bit slot), `I2S_16_EXT` (16 in 32), `I2S_24` (24 in 32), `I2S_32` |
| `rate_hz` | Sampling rate (word select frequency); a target ignores it, pass `0u` |

The divider is computed at build time from the peripheral's clock. It is a
build error when the rate cannot be made to within 1 %, or when the divider
(`I2SDIV` 2..255 with the odd bit) is out of range:

```text
I2S rate not reachable within 1 % (or the divider is out of range) from this peripheral clock
```

Word select frequency = clock / (frame bits x (2 x I2SDIV + ODD)), where a frame
is 32 bits for `I2S_16` and 64 for the other formats; with `I2S_MCLK_OUT` it is
clock / (256 x (2 x I2SDIV + ODD)). The pins (WS, CK, SD, MCK) go in `BOARD_PINS`
as `AF` pins.

## Streaming

A sample is an `int16_t` for `I2S_16` and `I2S_16_EXT`, an `int32_t` for `I2S_24` and
`I2S_32`. Left and right alternate, and `nsamples` counts both.

For `I2S_24` and `I2S_32` store and read samples through `I2S_WORD()`:
`buf[i] = I2S_WORD(sample)`. On the F401 and G071 the data register is 16 bits wide
and takes the upper half of a sample first, so the macro swaps the two half-words
of the `int32_t` in memory; on the G564 it changes nothing. Where the 24 bits sit
in the word (right aligned on the G564 per ST's LL header) has not been
checked on the other two chips.

```c
static int16_t out[512];                                 /* 256 frames */
i2s_start(I2S_I2S2, out, FW_ARRAY_LEN(out), DMA_CIRCULAR);   /* plays for ever */
i2s_stop(I2S_I2S2);
```

| Macro | Does |
|---|---|
| `i2s_start(stem, buf, nsamples, flags)` | Starts the DMA and the peripheral in the direction `i2s_init` chose. `flags` is `0` or `DMA_CIRCULAR` |
| `i2s_wait(stem)` | After a one-pass start: waits for the last sample, stops |
| `i2s_stop(stem)` | Stops now; a transmitter first lets the frame on the bus end |
| `i2s_remaining(stem)` | Samples left in this pass; in a circular stream the next one is `nsamples - remaining` |

For double buffering, set a handler before starting. The route is
`<stem>_TX_DMA` or `<stem>_RX_DMA` (the same as the SPI's):

```c
static void on_half(uint32_t ev)
{
    if (ev & DMA_EV_HALF) { /* out[0 .. 255] may be refilled */ }
    if (ev & DMA_EV_DONE) { /* out[256 .. 511] may be refilled */ }
}

dma_on_event(I2S_I2S2_TX_DMA, 2u, on_half);
i2s_start(I2S_I2S2, out, FW_ARRAY_LEN(out), DMA_CIRCULAR);
```

A TrustZone non-secure image needs the DMA interrupt in `CFG_TZ_NS_IRQS`, as for
any DMA handler ([DMA](dma.md)). `CFG_DMA_USES` lists the SPI names: write
`X(SPI_SPI2_TX)`, not an `I2S_` name.

An overrun (receive) or underrun (transmit) is not reported: the stream goes on
with a gap. Keep the DMA refilled in time.

## Chip notes

- F401: the I2S clock is PLLI2S, which shares the main PLL's input and `CFG_PLL_M`:
  `(source / CFG_PLL_M) * CFG_I2S_PLL_N / CFG_I2S_PLL_R`, default 2 MHz x 192 / 5 =
  76.8 MHz (exact for 8, 16, 32, 48, 96 kHz, and 44.1 kHz within 0.8 %). For
  44.1 kHz to better than 0.01 % at 16 bits, `CFG_I2S_PLL_N=127u` and
  `CFG_I2S_PLL_R=3u` give 84.67 MHz and a divider of 60. The F401 needs the
  VCO (input x N) between 192 and 432 MHz, which `chip.h` checks.
- G071: SPI1 and I2S1 share their interrupt and DMA requests, so use one of them
  at a time.
- G564: the kernel clock is `RCC_CCIPR3`'s selection, the bus clock by default;
  the master keeps driving CK and WS between streams (`AFCNTR`).
- Not supported: PCM modes, full duplex (I2S2ext on the F4), the 4-wire "extended"
  format, interrupt-driven transfers.

## Useful macros

| Macro | Gives |
|---|---|
| `I2S_PRESCALER(clk, rate, format, mode)` | `2 x I2SDIV + ODD` |
| `I2S_RATE(clk, rate, format, mode)` | The sampling rate you actually get |
| `I2S_RATE_OK(clk, rate, format, mode)` | Whether that is within 1 % and the divider fits |
| `<stem>_CLK_HZ` | The clock the divider is made from |
| `I2S_WORD(x)` | A 24/32-bit sample as it must be in the buffer (swapped halves on F401, G071) |

```c
#define FS I2S_RATE(I2S_I2S2_CLK_HZ, 44100u, I2S_16, I2S_MASTER_TX)
```
