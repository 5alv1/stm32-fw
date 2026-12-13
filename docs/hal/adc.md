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
- The result is relative to the analog supply: `raw * VREF / 4095`.

Instance: `ADC_ADC1`.
