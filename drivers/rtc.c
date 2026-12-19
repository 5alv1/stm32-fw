/* rtc.c - calendar and wake-up (see rtc.h). Parts without a wake-up timer
 * (F030) use alarm A instead. */
#include "rtc.h"

#if FW_RTC_VERSION == 1
#include "rtc_v1.h"
#else
#include "rtc_v2.h"
#endif

#if CFG_RTC_CLOCK == RTC_CLK_LSE
#define PREDIV_A 127u /* 32768 Hz / 128 / 256 = 1 Hz */
#define PREDIV_S 255u
#elif CFG_RTC_CLOCK == RTC_CLK_LSI
#define PREDIV_A 124u
#define PREDIV_S (CHIP_LSI_HZ / (PREDIV_A + 1u) - 1u)
FW_STATIC_ASSERT(CHIP_LSI_HZ % (PREDIV_A + 1u) == 0u, "no 1 Hz from this LSI");
#else
#error "CFG_RTC_CLOCK must be RTC_CLK_LSI or RTC_CLK_LSE"
#endif
#define PRER_VALUE (PREDIV_A << 16 | PREDIV_S)

/* CR.WUCKSEL: the calendar's 1 Hz clock. The second code adds 65536 to the
 * 16-bit counter in WUTR. */
#define CR_WUCKSEL_1HZ      (4u)
#define CR_WUCKSEL_1HZ_LONG (6u)

/* chip.h clears this where rtc.c must not reset the backup domain. */
#ifndef CHIP_RTC_CAN_RESET
#define CHIP_RTC_CAN_RESET 1
#endif

static void (*wake_handler)(void);
static void (*alarm_handler)(void);

/* Alarm A's interrupt: the wake-up's where the chip has one vector for both. */
#ifdef CHIP_RTC_ALARM_ISR
#define ALARM_EXTI_ENABLE() CHIP_RTC_ALARM_EXTI_ENABLE()
#define ALARM_EXTI_CLEAR()  CHIP_RTC_ALARM_EXTI_CLEAR()
#else
#define ALARM_EXTI_ENABLE() CHIP_RTC_EXTI_ENABLE()
#define ALARM_EXTI_CLEAR()  CHIP_RTC_EXTI_CLEAR()
#endif
static volatile uint32_t unlocked; /* calls of unlock() without their lock() */

/* These nest: the interrupt handler may run while the code it interrupted has
 * the registers open, and must neither close them nor restart the key sequence. */
static void unlock(void)
{
    /* Also for calls that come before rtc_init(): on the G5 a write to RTC_SCR
     * with the PWR protection on hangs the chip (ES0656 2.12.3). */
    CHIP_RTC_UNLOCK_BACKUP();
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (unlocked++ == 0u) {
        RTC->WPR = 0xCAu;
        RTC->WPR = 0x53u;
    }
    __set_PRIMASK(primask);
}

static void lock(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (--unlocked == 0u) {
        RTC->WPR = 0xFFu;
    }
    __set_PRIMASK(primask);
}

/* Binary to BCD and back without a divide (Cortex-M0 has none). */
static uint32_t to_bcd(uint32_t value)
{
    uint32_t tens = 0;
    for (; value >= 10u; value -= 10u) {
        tens++;
    }
    return tens << 4 | value;
}

static uint32_t from_bcd(uint32_t bcd)
{
    return (bcd >> 4) * 10u + (bcd & 15u);
}

static enum fw_status enter_init(void)
{
    RTC_LL_STATE |= RTC_ICSR_INIT_BIT;
    return fw_wait_set(&RTC_LL_STATE, RTC_ICSR_INITF_BIT);
}

static void leave_init(void)
{
    bool entered = RTC_LL_STATE & RTC_ICSR_INITF_BIT;
    RTC_LL_STATE &= ~RTC_ICSR_INIT_BIT;
#ifdef RTC_LL_AFTER_INIT
    if (entered) {
        RTC_LL_AFTER_INIT();
    }
#else
    (void)entered;
#endif
}

/* Starts the selected oscillator, if it is not running, and waits for it. */
static enum fw_status start_oscillator(void)
{
#if CFG_RTC_CLOCK == RTC_CLK_LSE
    CHIP_RTC_BDCR |= CHIP_RTC_LSEON;
    /* A crystal takes up to two seconds to start. */
    uint32_t start = millis();
    while (!(CHIP_RTC_BDCR & CHIP_RTC_LSERDY)) {
        if (millis() - start >= 5000u) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
#else
    CHIP_RTC_LSI_REG |= CHIP_RTC_LSION;
    return fw_wait_set(&CHIP_RTC_LSI_REG, CHIP_RTC_LSIRDY);
#endif
}

/* Makes CFG_RTC_CLOCK the RTC's source. Only a reset of the backup domain can
 * replace another one. */
static enum fw_status select_clock(void)
{
    uint32_t wanted = (uint32_t)CFG_RTC_CLOCK << CHIP_RTC_SEL_POS;
    uint32_t selected = CHIP_RTC_BDCR & CHIP_RTC_SEL_MASK;
    if (selected != 0u && selected != wanted && !CHIP_RTC_CAN_RESET) {
        return FW_ERR_RANGE;
    }
    /* Before any reset: a dead crystal must not cost the time. */
    enum fw_status status = start_oscillator();
    if (status != FW_OK || selected == wanted) {
        return status;
    }
    if (selected != 0u) {
        uint32_t keep = CHIP_RTC_BDCR & CHIP_RTC_KEEP;
        CHIP_RTC_BDCR |= CHIP_RTC_BDRST;
        CHIP_RTC_BDCR &= ~CHIP_RTC_BDRST;
        CHIP_RTC_BDCR = keep;
        status = start_oscillator(); /* the reset stopped it */
    }
    if (status == FW_OK) {
        CHIP_RTC_BDCR |= wanted;
    }
    return status;
}

/* Disarms, with the registers already unlocked. */
static void disarm(void)
{
#ifdef RTC_CR_WUTE
    RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
    RTC_LL_CLEAR_WAKEUP();
#else
    RTC->CR &= ~(RTC_CR_ALRAE | RTC_CR_ALRAIE);
    RTC_LL_CLEAR_ALARM();
#endif
    CHIP_RTC_EXTI_CLEAR();
    /* The flag outlives a reset (backup domain), so the interrupt may be
     * pending in the NVIC even though nobody enabled it yet. */
    NVIC_ClearPendingIRQ(CHIP_RTC_IRQN);
}

#ifdef RTC_CR_WUTE
/* Alarm A, with the registers already unlocked. */
static void alarm_disarm(void)
{
    RTC->CR &= ~(RTC_CR_ALRAE | RTC_CR_ALRAIE);
    RTC_LL_CLEAR_ALARM();
    ALARM_EXTI_CLEAR();
    NVIC_ClearPendingIRQ(CHIP_RTC_ALARM_IRQN);
}
#else
/* Without a wake-up timer the wake-up is alarm A. */
static void alarm_disarm(void)
{
    disarm();
}
#endif

enum fw_status rtc_init(void)
{
    CHIP_RTC_UNLOCK_BACKUP();
    enum fw_status status = select_clock();
    if (status != FW_OK) {
        return status;
    }
    CHIP_RTC_BDCR |= CHIP_RTC_RTCEN;

    unlock();
    if (!(RTC->CR & RTC_CR_BYPSHAD)) {
        RTC->CR |= RTC_CR_BYPSHAD; /* reads need no resynchronisation after Stop */
    }
    /* A wake-up that ran out with nobody to take it, such as the one that ended
     * Standby: left set, it would end the next Standby at once. */
    if (RTC_LL_WAKE_EXPIRED() && !NVIC_GetEnableIRQ(CHIP_RTC_IRQN)) {
        disarm();
    }
#ifdef RTC_CR_WUTE
    /* The same for an alarm that went off while nobody listened. */
    if (RTC_LL_ALARM_FLAG() && !NVIC_GetEnableIRQ(CHIP_RTC_ALARM_IRQN)) {
        alarm_disarm();
    }
#endif
    if (RTC->PRER != PRER_VALUE) {
        status = enter_init();
        if (status == FW_OK) {
            /* Two writes, the synchronous part first. */
            RTC->PRER = PREDIV_S;
            RTC->PRER = PRER_VALUE;
        }
        leave_init();
    }
    lock();
    return status;
}

bool rtc_is_set(void)
{
    return RTC_LL_STATE & RTC_ICSR_INITS_BIT; /* the year is not 2000 */
}

static bool valid(const struct rtc_time *t)
{
    static const uint8_t days[12] = {31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u};
    if (t->year < 2001u || t->year > 2099u || t->month < 1u || t->month > 12u || t->day < 1u) {
        return false;
    }
    uint32_t last = days[t->month - 1u] + (t->month == 2u && (t->year & 3u) == 0u ? 1u : 0u);
    return t->day <= last && t->hour < 24u && t->minute < 60u && t->second < 60u;
}

static uint32_t time_register(uint32_t hour, uint32_t minute, uint32_t second)
{
    return to_bcd(hour) << RTC_TR_HU_Pos | to_bcd(minute) << RTC_TR_MNU_Pos | to_bcd(second);
}

#ifndef RTC_CR_WUTE
/* The alarm that stands in for a wake-up timer holds a time of day, so setting
 * the clock would move it. In initialisation mode (the calendar stands still
 * and ALRMAR is writable), before TR changes: moves a pending alarm so that as
 * many seconds remain on the new clock, with ALRAE off until that clock runs.
 * ALRAIE stays on and marks the wake-up as armed. */
static bool move_alarm(const struct rtc_time *t)
{
    /* A date alarm (MSK4 clear, see rtc_alarm_setup) follows the calendar. */
    if (!(RTC->CR & RTC_CR_ALRAIE) || (RTC_LL_STATE & RTC_ISR_ALRAF) ||
        !(RTC->ALRMAR & RTC_ALRMAR_MSK4)) {
        return false;
    }
    struct rtc_time now;
    rtc_get(&now);
    uint32_t a = RTC->ALRMAR;
    uint32_t at = from_bcd(a >> RTC_ALRMAR_HU_Pos & 0x3Fu) * 3600u +
                  from_bcd(a >> RTC_ALRMAR_MNU_Pos & 0x7Fu) * 60u + from_bcd(a & 0x7Fu);
    uint32_t from = now.hour * 3600u + now.minute * 60u + now.second;
    uint32_t left = at > from ? at - from : at + 86400u - from;
    if (left >= 86400u) {
        left = 1u; /* its second is the current one */
    }
    at = t->hour * 3600u + t->minute * 60u + t->second + left;
    if (at >= 86400u) {
        at -= 86400u;
    }
    uint32_t hour = 0, minute = 0;
    for (; at >= 3600u; at -= 3600u) {
        hour++;
    }
    for (; at >= 60u; at -= 60u) {
        minute++;
    }
    RTC->CR &= ~RTC_CR_ALRAE;
    RTC->ALRMAR = RTC_ALRMAR_MSK4 | time_register(hour, minute, at);
    return true;
}
#endif

enum fw_status rtc_set(const struct rtc_time *t)
{
    if (!valid(t)) {
        return FW_ERR_RANGE;
    }
    unlock();
    enum fw_status status = enter_init();
#ifndef RTC_CR_WUTE
    bool moved = status == FW_OK && move_alarm(t);
#endif
    if (status == FW_OK) {
        RTC->TR = time_register(t->hour, t->minute, t->second);
        /* The weekday is not used, but 0 is not a legal one. */
        RTC->DR = to_bcd(t->year - 2000u) << RTC_DR_YU_Pos | 1u << RTC_DR_WDU_Pos |
                  to_bcd(t->month) << RTC_DR_MU_Pos | to_bcd(t->day);
    }
    leave_init();
#ifndef RTC_CR_WUTE
    if (moved) {
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        if (RTC->CR & RTC_CR_ALRAIE) { /* not cancelled by a handler meanwhile */
            RTC->CR |= RTC_CR_ALRAE;
        }
        __set_PRIMASK(primask);
    }
#endif
    lock();
    return status;
}

void rtc_get(struct rtc_time *t)
{
    uint32_t tr, dr;
    do { /* without shadow registers a second may tick between the reads */
        tr = RTC->TR;
        dr = RTC->DR;
    } while (tr != RTC->TR);
    t->hour = (uint8_t)from_bcd(tr >> RTC_TR_HU_Pos & 0x3Fu);
    t->minute = (uint8_t)from_bcd(tr >> RTC_TR_MNU_Pos & 0x7Fu);
    t->second = (uint8_t)from_bcd(tr & 0x7Fu);
    t->year = (uint16_t)(2000u + from_bcd(dr >> RTC_DR_YU_Pos & 0xFFu));
    t->month = (uint8_t)from_bcd(dr >> RTC_DR_MU_Pos & 0x1Fu);
    t->day = (uint8_t)from_bcd(dr & 0x3Fu);
}

void rtc_wake_cancel(void)
{
    unlock();
    disarm();
    lock();
}

enum fw_status rtc_wake_setup(uint32_t seconds, uint32_t priority, void (*handler)(void))
{
    if (seconds == 0u || seconds > RTC_WAKE_MAX) {
        return FW_ERR_RANGE;
    }
    unlock();
    disarm();
    wake_handler = handler;
    enum fw_status status;
#ifdef RTC_CR_WUTE
    /* In initialisation mode (a handler that interrupted rtc_set()) WUTR may
     * be written without the flag. */
    status = RTC_LL_STATE & RTC_ICSR_INITF_BIT
                 ? FW_OK
                 : fw_wait_set(&RTC_LL_STATE, RTC_LL_WUT_WRITABLE);
    if (status == FW_OK) {
        disarm(); /* it may have expired once more while stopping */
        uint32_t count = seconds - 1u, select = CR_WUCKSEL_1HZ;
        if (count > 0xFFFFu) {
            count -= 0x10000u;
            select = CR_WUCKSEL_1HZ_LONG;
        }
        RTC->WUTR = count;
        RTC->CR = (RTC->CR & ~RTC_CR_WUCKSEL) | select;
        RTC->CR |= RTC_CR_WUTE | RTC_CR_WUTIE;
    }
#else
    status = fw_wait_set(&RTC_LL_STATE, RTC_ISR_ALRAWF);
    /* The alarm compares the time of day only, so one that is armed after its
     * second has passed matches a day later. Two things can make it late: the
     * tick coming between the time read and ALRAE (SSR counts down to it: with
     * less than 1/32 s left on a one-second wait, let it pass first), and an
     * interrupt taking long between the check, the read and ALRAE. Interrupts
     * are masked from the check to ALRAE. They stay enabled while waiting for
     * the tick, since masked SysTick would stop the timeout. If the caller has
     * them masked, the wait ends with the tick (under a second). */
    uint32_t begin = millis();
    while (status == FW_OK) {
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        bool fits = seconds != 1u || RTC->SSR >= (PREDIV_S + 1u) / 32u;
        if (fits) {
            /* The time of day `seconds` from now; the date is not compared. */
            struct rtc_time now;
            rtc_get(&now);
            uint32_t at = now.hour * 3600u + now.minute * 60u + now.second + seconds;
            if (at >= 86400u) {
                at -= 86400u;
            }
            uint32_t hour = 0, minute = 0;
            for (; at >= 3600u; at -= 3600u) {
                hour++;
            }
            for (; at >= 60u; at -= 60u) {
                minute++;
            }
            RTC->ALRMAR = RTC_ALRMAR_MSK4 | time_register(hour, minute, at);
            RTC->ALRMASSR = 0u; /* whole seconds */
            RTC->CR |= RTC_CR_ALRAE | RTC_CR_ALRAIE;
        }
        __set_PRIMASK(primask);
        if (fits) {
            break;
        }
        if (millis() - begin >= CFG_IO_TIMEOUT_MS) {
            status = FW_ERR_TIMEOUT;
        }
    }
#endif
    lock();
    if (status == FW_OK) {
        CHIP_RTC_EXTI_ENABLE();
        NVIC_SetPriority(CHIP_RTC_IRQN, priority);
        NVIC_EnableIRQ(CHIP_RTC_IRQN);
    }
    return status;
}

/* Days since 2000-01-01 (year 2000..2099, month and day valid). No divides. */
static uint32_t day_number(uint32_t year, uint32_t month, uint32_t day)
{
    static const uint16_t before[12] = {0u,   31u,  59u,  90u,  120u, 151u,
                                        181u, 212u, 243u, 273u, 304u, 334u};
    uint32_t y = year - 2000u;
    /* Leap years from 2000 up to the year before this one: 2000 is one. */
    uint32_t days = y * 365u + ((y + 3u) >> 2) + before[month - 1u] + day - 1u;
    if (month > 2u && (y & 3u) == 0u) {
        days++;
    }
    return days;
}

enum fw_status rtc_alarm_setup(const struct rtc_time *t, uint32_t priority, void (*handler)(void))
{
    if (!valid(t)) {
        return FW_ERR_RANGE;
    }
    unlock();
    alarm_disarm();
    alarm_handler = handler;
    enum fw_status status = FW_OK;
#ifdef RTC_LL_ALARM_WRITABLE
    status = fw_wait_set(&RTC_LL_STATE, RTC_LL_ALARM_WRITABLE);
#endif
    if (status == FW_OK) {
        /* From the clock reading to ALRAE no interrupt may take long: the 2 s
         * margin below is what makes the alarm safe against the clock ticking
         * in between. */
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        struct rtc_time now;
        rtc_get(&now);
        int32_t days = (int32_t)day_number(t->year, t->month, t->day) -
                       (int32_t)day_number(now.year, now.month, now.day);
        int32_t left = days * 86400 +
                       ((int32_t)(t->hour * 3600u + t->minute * 60u + t->second) -
                        (int32_t)(now.hour * 3600u + now.minute * 60u + now.second));
        if (days < 0 || days > (int32_t)RTC_ALARM_MAX_DAYS || left < 2) {
            status = FW_ERR_RANGE;
        } else {
            /* Day of the month, hours, minutes and seconds all compared: MSKx
             * clear, WDSEL clear (date), PM clear (24 h). */
            RTC->ALRMAR = to_bcd(t->day) << RTC_ALRMAR_DU_Pos |
                          time_register(t->hour, t->minute, t->second);
            RTC->ALRMASSR = 0u; /* whole seconds */
            RTC->CR |= RTC_CR_ALRAE | RTC_CR_ALRAIE;
        }
        __set_PRIMASK(primask);
    }
    lock();
    if (status == FW_OK) {
        ALARM_EXTI_ENABLE();
        NVIC_SetPriority(CHIP_RTC_ALARM_IRQN, priority);
        NVIC_EnableIRQ(CHIP_RTC_ALARM_IRQN);
    }
    return status;
}

void rtc_alarm_cancel(void)
{
    unlock();
    alarm_disarm();
    lock();
}

/* Alarm A went off: once only. */
static void alarm_fired(void)
{
    rtc_alarm_cancel();
    if (alarm_handler) {
        alarm_handler();
    }
}

/* Weak, like the other drivers' handlers; see tim.c. */
void CHIP_RTC_ISR(void);
__attribute__((weak)) void CHIP_RTC_ISR(void)
{
#ifndef RTC_CR_WUTE
    /* One alarm for both: a date alarm has MSK4 clear. */
    if (!(RTC->ALRMAR & RTC_ALRMAR_MSK4)) {
        alarm_fired();
        return;
    }
#elif !defined(CHIP_RTC_ALARM_ISR)
    bool alarm_hit = (RTC->CR & RTC_CR_ALRAIE) && RTC_LL_ALARM_FLAG();
    bool wake_hit = (RTC->CR & RTC_CR_WUTIE) && RTC_LL_WAKE_EXPIRED();
    if (alarm_hit) {
        alarm_fired();
        if (!wake_hit) {
            return;
        }
    }
#endif
    rtc_wake_cancel(); /* once only */
    if (wake_handler) {
        wake_handler();
    }
}

#ifdef CHIP_RTC_ALARM_ISR
void CHIP_RTC_ALARM_ISR(void);
__attribute__((weak)) void CHIP_RTC_ALARM_ISR(void)
{
    alarm_fired();
}
#endif
