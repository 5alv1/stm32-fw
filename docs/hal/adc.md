# ADC

Header: `adc.h`. Single conversions started by software, 12 bit.

| Call | Does |
|---|---|
| `adc_init(stem)` | Clock, power up and, where the chip can, calibration; returns `enum fw_status` |
| `enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)` | Converts one channel: 0 to 4095 |

```c
uint16_t raw;

if (adc_init(ADC_ADC1) == FW_OK && adc_read(ADC1, 4u, &raw) == FW_OK) {
    console_put_u32(raw);
}
```

- The pin goes in `BOARD_PINS` as `ANALOG`. The datasheet gives its channel
  number, which is not checked.
- `CFG_ADC_SMP` (0 to 7) sets the sampling time. The default, 7, is the longest
  and suits high-impedance sources; lower it for faster conversions.
- After the calibration the ADC can silently drop its enable bit for 4 ADC
  clocks; `adc_init` sets it again until the ADC reports ready, within
  `CFG_IO_TIMEOUT_MS` (`FW_ERR_TIMEOUT` if not).
- G0: a new channel is written to `CHSELR` and the call waits (bounded by
  `CFG_IO_TIMEOUT_MS`, `FW_ERR_TIMEOUT` on failure) for `CCRDY`, since the
  start bit is ignored before it. The same channel again writes nothing and
  waits for nothing.
- L552: a conversion more than 1 ms after the previous one (or after the
  calibration) can be wrong (ES0448 2.6.7), so `adc_read` converts twice and
  returns the second result. It takes twice as long.
- The result is relative to the analog supply: `raw * VREF / 4095`.

Instance: `ADC_ADC1`.

## With DMA

`adc_start_dma` for continuous conversion, see [DMA](dma.md).

- L552: the first sample after `adc_start_dma` can be wrong (ES0448 2.6.7, see
  above) and is not removed: ignore `buf[0]` of the first pass. The samples
  after it follow each other closely; a sampling rate below 1 kHz would bring
  the erratum back, but continuous mode does not run that slowly.
- `adc_init` on an ADC that is already on changes nothing, so it does not
  interrupt a stream.
- F4: `adc_stop_dma` switches the ADC off and on again, which ends the
  conversion in progress (RM0368 11.3.1), so that its end-of-conversion flag
  cannot answer the next `adc_read`. It costs the 3 us start-up time.
- If the buffer stops filling (a DMA error or an overrun), `adc_stop_dma` then
  `adc_start_dma` recovers: starting clears the overrun flag.
- Nothing reports an overrun: the ADC stops issuing DMA requests until the flag
  is cleared, so the handler's calls just stop. It takes something that keeps
  the DMA from the bus or halts it (a debugger, for instance). Code that must
  not miss this checks that its handler is still being called.

## Useful macros

The ADC has no macros of its own. `ADC_ADC1_CLK_HZ` gives the bus clock it is
attached to, and `FW_ARRAY_LEN` helps when reading a list of channels:

```c
static const uint8_t channels[] = {0u, 1u, 4u};
uint16_t values[FW_ARRAY_LEN(channels)];

for (size_t i = 0; i < FW_ARRAY_LEN(channels); i++) {
    adc_read(ADC1, channels[i], &values[i]);
}
```
