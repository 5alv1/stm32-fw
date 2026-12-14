# Clock and timed wake-up (RTC)

`rtc.h` keeps date and time through resets and Standby, and wakes the chip
after a number of seconds. All five boards' chips have it.

| Function | Does |
|---|---|
| `enum fw_status rtc_init(void)` | Starts the oscillator and clock; keeps the time |
| `bool rtc_is_set(void)` | False until the time has been set since power was lost |
| `enum fw_status rtc_set(const struct rtc_time *t)` | Sets date and time; `FW_ERR_RANGE` if there is no such date |
| `void rtc_get(struct rtc_time *t)` | Reads them |
| `rtc_wake_after(seconds, priority[, handler])` | One interrupt in 1 to 86399 s; ends Stop and Standby |
| `void rtc_wake_cancel(void)` | Forgets it |

```c
static void on_wake(void) { /* ... */ }

rtc_init();
rtc_wake_after(10u, 2u, on_wake);
pwr_stop();                      /* back after 10 s */

rtc_wake_after(3600u, 2u);
pwr_standby(0u);                 /* a reset in an hour */
```

The LSI is the default clock source and is not accurate: expect a few percent,
and up to tens of percent on the F030. A board with a 32.768 kHz crystal can
set `CFG_RTC_CLOCK RTC_CLK_LSE`; changing the source resets the backup domain,
which loses the time. The F030 has no wake-up timer, so `rtc_wake_after` uses
alarm A there.

With TrustZone the L5's secure image hands the RTC to the non-secure one
(`chip/stm32l5/tz.c`); the G5's is non-secure from reset as far as its headers
say, which has not been tried. List the interrupt in `CFG_TZ_NS_IRQS`:
`#define CFG_TZ_NS_IRQS(X) X(CHIP_RTC_IRQN)`.

Tried on the F030R8 and on the L552 with TrustZone; not on the other chips.

## Useful macros

| Macro | Gives |
|---|---|
| `RTC_WAKE_MAX` | Longest wake-up time in seconds |
| `CHIP_RTC_IRQN` | The wake-up interrupt |
| `CHIP_LSI_HZ` | Nominal frequency of the internal oscillator |
