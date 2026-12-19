# DAC

`dac.h` drives the 12-bit analog outputs of the L552, G564 and G071. The F030
and F401 have none.

| Function | Does |
|---|---|
| `dac_init(DAC_DAC1, channel)` | Enables channel 1 (PA4) or 2 (PA5); the G564 has only 1 |
| `void dac_write(DAC_TypeDef *d, unsigned channel, uint16_t value)` | 0 to 4095, of VDDA |
| `dac_trigger(DAC_DAC1, channel, source)` | The output follows a write only at a trigger (below); `DAC_TRIG_NONE` goes back to every write |
| `enum fw_status dac_trigger_now(DAC_TypeDef *d, unsigned channel)` | Software trigger; `FW_ERR_RANGE` unless the source is `DAC_TRIG_SOFTWARE` |
| `dac_start_dma(DAC_DAC1, channel, buf, count, mode)` | One 16-bit sample from `buf` per trigger, by DMA; `DAC_DMA_ONCE` or `DAC_DMA_CIRCULAR` |
| `dac_stop_dma(DAC_DAC1, channel)` | Stops it and clears the underrun flag |
| `bool dac_dma_underrun(DAC_TypeDef *d, unsigned channel)` | A trigger came before DMA had the next sample |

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

## Triggers

With a trigger the value written waits in the holding register and moves to the
output at the next trigger (a software one takes one bus clock; a timer's
a few more).

```c
dac_trigger(DAC_DAC1, 1u, DAC_TRIG_SOFTWARE);
dac_write(DAC1, 1u, 100u);
dac_trigger_now(DAC1, 1u);   /* the output changes now */
```

Sources are `DAC_TRIG_SOFTWARE`, `DAC_TRIG_NONE`, and `DAC_TRIG_TIM_<timer stem>`
from `chip.h`, for the timers that the chip's DAC can use (codes from ST's
`stm32*_ll_dac.h`, `LL_DAC_TRIG_EXT_*_TRGO`; they differ between chips):

| Chip | Timers |
|---|---|
| G071 | `TIM_TIM1`, `TIM_TIM2`, `TIM_TIM3` |
| L552 | `TIM_TIM1`, `TIM_TIM2`, `TIM_TIM6` |
| G564 | `TIM_TIM1`, `TIM_TIM6` |

Another source is a TSEL code below 16 (the other sources of the reference
manual table); `dac_trigger` accepts it. The channel is switched off while the
trigger fields change and on again after the 10 us start-up time, so set the
trigger before the output matters.

## Waveforms by DMA

The timer sets the sample rate, the DMA moves the samples:

```c
static const uint16_t wave[64] = { /* 12 bit, right aligned */ };

dac_init(DAC_DAC1, 1u);
dac_trigger(DAC_DAC1, 1u, DAC_TRIG_TIM_TIM6);
dac_start_dma(DAC_DAC1, 1, wave, 64u, DAC_DMA_CIRCULAR);
timer_trigger_start(TIM_TIM6, 64u * 1000u);       /* 1 kHz wave */
/* ... */
dac_stop_dma(DAC_DAC1, 1);
timer_stop(TIM6);
```

Notes:

- The channel is written as a bare `1` or `2` in `dac_start_dma`: it is pasted
  into the route name `DAC_DAC1_CH1_DMA`.
- Samples are 16-bit words; bits 15 to 12 are ignored by the DAC. The call
  returns `FW_ERR_RANGE` when the channel has no trigger (every write would
  request a sample), and the DMA's own status otherwise (`count` is at most
  65535).
- Routes: the DAC's requests are `LL_DMAMUX_REQ_DAC1_CH1/2` (L552: 7 and 8;
  G071: 8 and 9) and `LL_GPDMA1_REQUEST_DAC1_CH1` (G564: 2). Name them in
  `CFG_DMA_USES` as `X(DAC_DAC1_CH1)` and `X(DAC_DAC1_CH2)`.
- If triggers come faster than DMA serves them the DAC sets an underrun flag
  and stops asking. `dac_dma_underrun` reads it; `dac_stop_dma` and a new
  `dac_start_dma` restart.
- Triangle and noise waves, sample-and-hold and the sawtooth of the G5 are not
  offered.

## Useful macros

| Macro | Gives |
|---|---|
| `FW_DAC_VERSION` | Nonzero where there is a DAC |
| `DAC_DAC1_CHANNELS` | Channels of the instance |
| `DAC_TRIG_TIM_<stem>` | TSEL code of a timer's TRGO, where the DAC can use it |
| `DAC_DAC1_CH1_DMA` | The DMA route of channel 1 |
