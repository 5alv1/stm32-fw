# Clock and timed wake-up (RTC)

`rtc.h` keeps date and time through resets and Standby, and wakes the chip
after a number of seconds. All five boards' chips have it.

| Function | Does |
|---|---|
| `enum fw_status rtc_init(void)` | Starts the oscillator and clock; keeps the time; drops an expired, unheard wake-up |
| `bool rtc_is_set(void)` | False until the time has been set since power was lost |
| `enum fw_status rtc_set(const struct rtc_time *t)` | Sets date and time; `FW_ERR_RANGE` if there is no such date |
| `void rtc_get(struct rtc_time *t)` | Reads them |
| `rtc_wake_after(seconds, priority[, handler])` | One interrupt in 1 to 86399 s; ends Stop and Standby |
| `void rtc_wake_cancel(void)` | Forgets it |
| `rtc_alarm_at(&when, priority[, handler])` | One interrupt when the calendar reaches `when`; ends Stop and Standby |
| `void rtc_alarm_cancel(void)` | Forgets it |

```c
static void on_wake(void) { /* ... */ }

rtc_init();
rtc_wake_after(10u, 2u, on_wake);
pwr_stop();                      /* back after 10 s */

rtc_wake_after(3600u, 2u);
pwr_standby(0u);                 /* a reset in an hour */
```

## Alarm by date

`rtc_alarm_at` waits for a date and time of day instead of a number of seconds:

```c
struct rtc_time when = {2027, 1, 5, 8, 30, 15};   /* 5 January 2027, 08:30:15 */
rtc_alarm_at(&when, 2u, on_alarm);
pwr_stop();                                       /* back at that second */
```

It uses alarm A, which compares the day of the month, hours, minutes and
seconds, but not month and year. To keep that match unique the date must lie
within `RTC_ALARM_MAX_DAYS` (27) calendar days after today, and at least 2
seconds ahead of the clock; otherwise `FW_ERR_RANGE`, as for a date that does
not exist. Set the clock first. A longer wait is two steps: wake up with
`rtc_wake_after` or an alarm on the way and arm the next one.

- One alarm at a time; a new call replaces the pending one. It fires once.
- It follows the calendar: `rtc_set` does not move it (unlike the F030's
  wake-up, below).
- Chips with a wake-up timer (L5, G5, G0, F4) keep alarm and `rtc_wake_after`
  side by side, each with its own handler. The F030 has one alarm for both:
  each call replaces the other, and `rtc_wake_cancel` cancels either.
- On the F4 the alarm is the `RTC_Alarm` vector (`CHIP_RTC_ALARM_IRQN`), not
  `RTC_WKUP`.
- An alarm that goes off while nothing listens (the one that ended Standby) is
  dropped by `rtc_init`, like a wake-up; `pwr_stop` drops it too.
- With TrustZone the L5 hands over alarm A with the rest of the RTC; list
  `CHIP_RTC_ALARM_IRQN` in `CFG_TZ_NS_IRQS`.

## Accuracy

`rtc_wake_after(N, ...)` is not exact to the second, even with a perfect clock.
Chips with a wake-up timer (L5, G5, G0, F4) load it with N - 1 and the first
interrupt comes between N - 1 and N + 1 seconds after the call (RM0438, WUTR:
the first WUTF is between WUT and WUT + 2 ck_wut cycles after WUTE is set). The
F030 matches an alarm on whole seconds of the calendar, so the interrupt comes
between N - 1 and N seconds after the call: up to one second early. Do not use
it for an interval shorter than a few seconds that has to be accurate; the
oscillator's error (below) comes on top. The wake-up that ends Standby never reaches its
handler (the chip resets); the next `rtc_init` clears it. Call `rtc_init` after
a reset before going to Standby again, or the flag left behind ends it at once.

`rtc_set` while a wake-up is pending does not move it. On the F030, where the
alarm holds a time of day, `rtc_set` rewrites the alarm so that the same number
of whole seconds remains on the new clock.

The LSI is the default clock source and is not accurate: expect a few percent,
and up to tens of percent on the F030. A board with a 32.768 kHz crystal can
set `CFG_RTC_CLOCK RTC_CLK_LSE`; changing the source resets the backup domain,
which loses the time and the other backup registers. On the L5 that reset also
erases SRAM2 (RM0438 RCC_BDCR.BDRST: "Reset the entire Backup domain and
SRAM2"), so do not keep anything there that has to survive a change of
`CFG_RTC_CLOCK`. The F030 has no wake-up timer, so `rtc_wake_after` uses
alarm A there; `rtc_wake_after(1, ...)` may first wait up to 31 ms for a tick
to pass.

With TrustZone the L5's secure image selects the RTC's clock and hands the RTC
to the non-secure one at boot (`chip/stm32l5/tz.c`); the G5's is non-secure from
reset as far as its headers say, which has not been tried. List the interrupt in
`CFG_TZ_NS_IRQS`: `#define CFG_TZ_NS_IRQS(X) X(CHIP_RTC_IRQN)`.

So on the L5 with TrustZone:

- Set `CFG_RTC_CLOCK` in `app/config.h`, which both images see. If another source
  is selected at boot, the secure image replaces it by resetting the backup
  domain, which loses the time and the backup registers, whether or not the
  application calls `rtc_init`.
- `#define CFG_TZ_NS_RTC 0` leaves the RTC secure and untouched, and `rtc.h`
  does not work in the non-secure image.
- The non-secure `rtc_init` never resets the backup domain; it returns
  `FW_ERR_RANGE` if it can see that the two images disagree.

Tried on the F030R8 and on the L552 with TrustZone; not on the other chips. The
LSE and the clearing of an expired wake-up have only run in the host tests; a
wake-up above 65536 s was set up on the L552 (clock source and counter read
back) but not waited for. Stop with an RTC wake-up ran on the F030 with the
debugger's keep-clocks bits cleared.

## Useful macros

| Macro | Gives |
|---|---|
| `RTC_WAKE_MAX` | Longest wake-up time in seconds |
| `RTC_ALARM_MAX_DAYS` | How far ahead `rtc_alarm_at` may be, in calendar days |
| `CHIP_RTC_IRQN` | The wake-up interrupt |
| `CHIP_RTC_ALARM_IRQN` | The alarm's interrupt (the same on all chips but the F4) |
| `CHIP_LSI_HZ` | Nominal frequency of the internal oscillator |
