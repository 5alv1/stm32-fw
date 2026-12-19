/* rtc.h - calendar clock and timed wake-up.
 *
 *   rtc_init();                                  // after time_init()
 *   if (!rtc_is_set()) {
 *       rtc_set(&(struct rtc_time){2026, 12, 14, 9, 30, 0});
 *   }
 *   rtc_wake_after(10u, 2u);                     // interrupt in 10 s
 *   pwr_stop();                                  // or pwr_standby(0)
 *
 * The clock runs through resets and Standby. The default oscillator is the
 * LSI, which is only good to a few percent (far less on the F0); a board with
 * a 32.768 kHz crystal can set CFG_RTC_CLOCK to RTC_CLK_LSE. */
#ifndef FW_RTC_H
#define FW_RTC_H

#include <stddef.h>

#include "status.h"

#define RTC_CLK_LSE 1
#define RTC_CLK_LSI 2 /* the values are RCC's RTCSEL codes */
#ifndef CFG_RTC_CLOCK
#define CFG_RTC_CLOCK RTC_CLK_LSI
#endif

struct rtc_time {
    uint16_t year; /* 2001..2099 */
    uint8_t month, day, hour, minute, second;
};

#define RTC_WAKE_MAX 86399u /* seconds: just under a day */

/* Starts the oscillator and the clock if they are not running; the time is kept
 * unless the clock source changes: that resets the backup domain (the time and
 * the backup registers; on the L5 also SRAM2). It also drops a wake-up that expired without
 * its interrupt (the one that ended Standby), so call it before pwr_standby().
 * FW_ERR_RANGE: another source is selected and this image may not reset the
 * backup domain (L5 with TrustZone, where the secure image does that). */
enum fw_status rtc_init(void);
/* False until rtc_set() has been called since the backup domain lost power. */
bool rtc_is_set(void);
enum fw_status rtc_set(const struct rtc_time *t);
void rtc_get(struct rtc_time *t);

/* rtc_wake_after(seconds, priority[, handler]): one interrupt after `seconds`
 * (1..RTC_WAKE_MAX), which also ends Stop and Standby. An enum fw_status. A new
 * call replaces the one that is pending.
 * Not exact to the second: with a wake-up timer (L5, G5, G0, F4) the interrupt
 * comes between seconds - 1 and seconds + 1 s after the call (RM0438: the first
 * WUTF is WUT to WUT + 2 ck_wut cycles after WUTE, and WUT = seconds - 1); the
 * F030 matches an alarm on whole calendar seconds, so between seconds - 1 and
 * seconds s: up to one second early. The oscillator's error comes on top. */
#define rtc_wake_after(seconds, ...) \
    FW_PICK2(__VA_ARGS__, FW_RTC_WAKE_FN, FW_RTC_WAKE, )(seconds, __VA_ARGS__)
#define FW_RTC_WAKE(seconds, priority) FW_RTC_WAKE_FN(seconds, priority, NULL)
#define FW_RTC_WAKE_FN(seconds, priority, handler)  \
    __extension__({                                 \
        FW_CHECK_NS_IRQ(CHIP_RTC_IRQN);             \
        rtc_wake_setup((seconds), (priority), (handler)); \
    })
enum fw_status rtc_wake_setup(uint32_t seconds, uint32_t priority, void (*handler)(void));
void rtc_wake_cancel(void);

/* rtc_alarm_at(&when, priority[, handler]): one interrupt when the calendar
 * reaches `when` (a date and time of day, to the second), which also ends Stop
 * and Standby. An enum fw_status.
 *   FW_ERR_RANGE: no such date, not at least 2 s ahead of the clock, or later
 *   than the end of the day RTC_ALARM_MAX_DAYS after today. The RTC's alarm
 *   compares the day of the month, not the month and the year; the limit keeps
 *   that match unique. Set the clock first (rtc_is_set()).
 * One alarm at a time: a new call replaces the pending one. On the F030 the
 * alarm is the one rtc_wake_after() uses, so each call replaces the other
 * kind and rtc_wake_cancel() also cancels this. The alarm follows the calendar,
 * not a count of seconds: rtc_set() does not move it (the F030's wake-up does
 * move, see above). The interrupt is on the RTC's second tick, so it comes at
 * `when` to within the oscillator's error. */
#define RTC_ALARM_MAX_DAYS 27u

/* chip.h gives the alarm its own vector where the chip has one (F4). */
#ifndef CHIP_RTC_ALARM_IRQN
#define CHIP_RTC_ALARM_IRQN CHIP_RTC_IRQN
#endif

#define rtc_alarm_at(when, ...) \
    FW_PICK2(__VA_ARGS__, FW_RTC_ALARM_FN, FW_RTC_ALARM, )(when, __VA_ARGS__)
#define FW_RTC_ALARM(when, priority) FW_RTC_ALARM_FN(when, priority, NULL)
#define FW_RTC_ALARM_FN(when, priority, handler)         \
    __extension__({                                      \
        FW_CHECK_NS_IRQ(CHIP_RTC_ALARM_IRQN);            \
        rtc_alarm_setup((when), (priority), (handler));  \
    })
enum fw_status rtc_alarm_setup(const struct rtc_time *when, uint32_t priority,
                               void (*handler)(void));
void rtc_alarm_cancel(void);

#endif
