# Timers and PWM

Header: `timer.h`. Frequencies are whole numbers of hertz and must be constants.
The real frequency is rounded to what the timer's dividers can make.

## Periodic interrupt

### `timer_start(stem, hz, priority[, handler])`

```c
static void control_loop(void)
{
    /* runs 1000 times a second */
}

timer_start(TIM_TIM3, 1000u, 2u, control_loop);
```

With a handler, the driver acknowledges the interrupt for you.

Without one, define the instance's handler and acknowledge it first:

```c
void TIM_TIM3_ISR(void)
{
    timer_ack(TIM3);
}
/* elsewhere */
timer_start(TIM_TIM3, 1000u, 2u);
```

Use one style per timer. If `TIM_TIM3_ISR` is defined, a handler passed for
`TIM3` is never called.

| Function | Does |
|---|---|
| `void timer_stop(TIM_TypeDef *t)` | Stops the counter and its interrupt (PWM on it stops too) |
| `void timer_ack(TIM_TypeDef *t)` | Clears the update flag |
| `timer_trigger_start(stem, hz)` | No interrupt; the update event goes out on TRGO at `hz`, to trigger a DAC ([DAC](dac.md)). `timer_stop` ends it |

`timer_trigger_start` sets `CR2.MMS` to 010 (update) after the first update
event, so the prescaler load does not make a trigger of its own. The other
timer outputs (reset, enable, compare) are not offered.

## PWM

| Call | Does |
|---|---|
| `pwm_init(stem, channel, hz)` | Starts `channel` (1 to 4) at `hz`, duty 0 |
| `void pwm_set(TIM_TypeDef *t, unsigned channel, uint32_t permille)` | Duty in 1/1000, 0 to 1000 (above is 1000) |

```c
pwm_init(TIM_TIM3, 1u, 20000u);   /* channel 1, 20 kHz */
pwm_set(TIM3, 1u, 250u);          /* 25.0 % */
```

- The pin goes in `BOARD_PINS` as an `AF` pin with the timer's AF number.
- One timer has one frequency: a second channel must repeat it, and do not mix
  PWM and `timer_start` on the same timer.
- Not every timer has four channels, and `TIM6` has none. The build does not
  check this: see the datasheet.
- The higher the frequency, the coarser the duty steps.
- 1000 is always 100 %: the compare value is set to the period plus one, which
  PWM mode 1 holds high. When that does not fit the register (period 0xFFFF on
  a 16-bit timer, 0xFFFFFFFF on a 32-bit one) the channel is forced high
  instead and the compare value is left alone; the next duty below 1000 puts
  the channel back in PWM mode and takes effect from the next period.

## Instances

| Family | Stems |
|---|---|
| F0 | `TIM_TIM1`, `TIM_TIM3`, `TIM_TIM14`, `TIM_TIM16` |
| G0 | `TIM_TIM1`, `TIM_TIM2`, `TIM_TIM3`, `TIM_TIM14` |
| F4 | `TIM_TIM1`, `TIM_TIM2`, `TIM_TIM3`, `TIM_TIM4` |
| L5, G5 | `TIM_TIM1`, `TIM_TIM2`, `TIM_TIM3`, `TIM_TIM6` |

## Useful macros

| Macro | Gives |
|---|---|
| `TIM_<instance>_ISR` | Handler name of that timer on this chip, so code works across families |
| `TIM_<instance>_IRQN` | Its interrupt number |
| `TIM_PSC(clk, hz)`, `TIM_ARR(clk, hz)` | Prescaler and reload for a frequency |
| `TIM_CHECK(clk, hz)` | Stops the build if `hz` is too high for `clk` |

The number of PWM duty steps at a frequency:

```c
#define PWM_STEPS (TIM_ARR(TIM_TIM3_CLK_HZ, 20000u) + 1u)
FW_STATIC_ASSERT(PWM_STEPS >= 1000u, "PWM too coarse at this frequency");
```
