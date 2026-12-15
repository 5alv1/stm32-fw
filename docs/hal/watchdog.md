# Watchdog

Header: `wdg.h`. The independent watchdog (IWDG) resets the chip if the program
stops feeding it. It runs from its own oscillator (LSI).

| Call | Does |
|---|---|
| `wdg_start(ms)` | Starts it with a period of `ms`, a constant |
| `void wdg_feed(void)` | Restarts the period |

```c
time_init();
wdg_start(500u);
for (;;) {
    /* work that takes well under 500 ms */
    wdg_feed();
}
```

- Once started it **cannot be stopped**.
- LSI is imprecise (tens of percent on some families): leave a wide margin.
- The longest period is about 26 s on F0 and 32 s elsewhere. A value out of
  range stops the build.
- A halt in the debugger does not freeze it unless you set the freeze bit in
  `DBGMCU`.
- Feed it from the main loop, not from a timer interrupt, which keeps running
  when the main loop is stuck.

## Useful macros

| Macro | Gives |
|---|---|
| `CHIP_LSI_HZ` | Nominal frequency of the watchdog's oscillator |
| `WDG_LSI_TICKS(ms)` | Oscillator ticks in `ms` (64 bits wide, so a very long period fails the range check instead of wrapping) |
| `WDG_PR(ms)`, `WDG_RELOAD(ms)` | Prescaler code and reload value used by `wdg_start` |

The period you actually get, at the nominal frequency:

```c
#define REAL_MS ((WDG_RELOAD(500u) + 1u) * (4u << WDG_PR(500u)) * 1000u / CHIP_LSI_HZ)
```
