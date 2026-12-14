# DAC

`dac.h` drives the 12-bit analog outputs of the L552, G564 and G071. The F030
and F401 have none.

| Function | Does |
|---|---|
| `dac_init(DAC_DAC1, channel)` | Enables channel 1 (PA4) or 2 (PA5); the G564 has only 1 |
| `void dac_write(DAC_TypeDef *d, unsigned channel, uint16_t value)` | 0 to 4095, of VDDA |

The pin goes in `BOARD_PINS` as `ANALOG`:

```c
X(DAC_OUT, A, 4, ANALOG, PP, NONE, LOW, 0, NS)
```

```c
dac_init(DAC_DAC1, 1u);
dac_write(DAC1, 1u, 2048u); /* half of the supply */
```

`dac_init` also sets the high-frequency interface mode that the L552 and G564
need above 80 MHz; there is nothing to configure.

## Useful macros

| Macro | Gives |
|---|---|
| `FW_DAC_VERSION` | Nonzero where there is a DAC |
| `DAC_DAC1_CHANNELS` | Channels of the instance |
