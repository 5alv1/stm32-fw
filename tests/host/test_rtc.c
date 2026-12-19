/* The calendar and wake-up (drivers/rtc.c). */
#include "rtc.h"
#include "sim.h"

#if FW_RTC_VERSION == 1
#ifdef RTC_ISR_WUTWF
#define RTC_ISR_WUTWF_OR_0 RTC_ISR_WUTWF
#else
#define RTC_ISR_WUTWF_OR_0 0u
#endif
#endif

void CHIP_RTC_ISR(void);
#ifdef CHIP_RTC_ALARM_ISR
void CHIP_RTC_ALARM_ISR(void);
#define ALARM_ISR CHIP_RTC_ALARM_ISR /* F4: a vector of its own */
#else
#define ALARM_ISR CHIP_RTC_ISR
#endif
static uint32_t fired, alarm_fired_count;

static void on_alarm(void)
{
    alarm_fired_count++;
}

static void on_wake(void)
{
    fired++;
}

#define IRQ_BIT    (1u << ((uint32_t)CHIP_RTC_IRQN % 32u))
#define IRQ_WORD   ((uint32_t)CHIP_RTC_IRQN / 32u)
#ifdef RTC_CR_WUTE
#define ARMED      (RTC_CR_WUTE | RTC_CR_WUTIE)
#else
#define ARMED      (RTC_CR_ALRAE | RTC_CR_ALRAIE)
#endif

/* The interrupt arriving inside a call that has the registers open. */
static uint32_t interrupt_now, wpr_after_isr, rearm;

static void rearm_on_wake(void)
{
    fired++;
    if (rearm) {
        CHECK(rtc_wake_after(7u, 2u, rearm_on_wake) == FW_OK);
    }
}

/* What the hardware reports once asked: oscillator running, registers open. */
static void ready(void)
{
    if (interrupt_now) {
        interrupt_now = 0;
        CHIP_RTC_ISR();
        wpr_after_isr = RTC->WPR;
    }
    HW(CHIP_RTC_LSI_REG) |= CHIP_RTC_LSIRDY;
#if FW_RTC_VERSION == 1
    HW(RTC->ISR) |= RTC_ISR_INITF | RTC_ISR_ALRAWF | RTC_ISR_WUTWF_OR_0;
#else
    HW(RTC->ICSR) |= RTC_ICSR_INITF | RTC_ICSR_WUTWF;
#endif
}

#ifndef RTC_CR_WUTE
static void tick_soon(void)
{
    static uint32_t calls;
    ready();
    if (++calls == 5u) {
        HW(RTC->TR) = 0x000011u;
        HW(RTC->SSR) = 300u;
    }
}
#endif

int main(void)
{
    sim_hw = ready;
    CHECK(rtc_init() == FW_OK);
    CHECK((CHIP_RTC_BDCR & CHIP_RTC_SEL_MASK) == (uint32_t)RTC_CLK_LSI << CHIP_RTC_SEL_POS);
    CHECK(CHIP_RTC_BDCR & CHIP_RTC_RTCEN);
    /* 1 Hz out of the LSI. */
    CHECK(((RTC->PRER >> 16) + 1u) * ((RTC->PRER & 0x7FFFu) + 1u) == CHIP_LSI_HZ);
    CHECK(RTC->WPR == 0xFFu); /* locked again */

    struct rtc_time t = {2026u, 12u, 31u, 23u, 59u, 58u}, back;
    CHECK(rtc_set(&t) == FW_OK);
    CHECK(RTC->TR == 0x235958u);
    CHECK((RTC->DR & 0xFF1F3Fu) == 0x261231u);
    rtc_get(&back);
    CHECK(back.year == 2026u && back.month == 12u && back.day == 31u);
    CHECK(back.hour == 23u && back.minute == 59u && back.second == 58u);

    /* Dates that do not exist. */
    t.month = 2u;
    t.day = 29u;
    CHECK(rtc_set(&t) == FW_ERR_RANGE); /* 2026 is not a leap year */
    t.year = 2028u;
    CHECK(rtc_set(&t) == FW_OK);
    t.year = 2000u;
    CHECK(rtc_set(&t) == FW_ERR_RANGE);
    t.year = 2026u;
    t.day = 1u;
    t.hour = 24u;
    CHECK(rtc_set(&t) == FW_ERR_RANGE);

    CHECK(rtc_wake_after(0u, 2u) == FW_ERR_RANGE);
    CHECK(rtc_wake_after(RTC_WAKE_MAX + 1u, 2u) == FW_ERR_RANGE);
    RTC->TR = 0x235958u;
    CHECK(rtc_wake_after(5u, 2u, on_wake) == FW_OK);
    /* A stale pending interrupt is dropped before the line is enabled. */
    CHECK((NVIC->ICPR[(uint32_t)CHIP_RTC_IRQN / 32u] >> ((uint32_t)CHIP_RTC_IRQN % 32u)) & 1u);
#ifdef RTC_CR_WUTE
    CHECK(RTC->WUTR == 4u);
    CHECK((RTC->CR & (RTC_CR_WUTE | RTC_CR_WUTIE | RTC_CR_WUCKSEL)) ==
          (RTC_CR_WUTE | RTC_CR_WUTIE | 4u));
#else
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000003u)); /* past midnight */
    CHECK(rtc_wake_after(3725u, 2u, on_wake) == FW_OK);  /* 1:02:05 */
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x010203u));
#endif
    CHECK((NVIC->ISER[(uint32_t)CHIP_RTC_IRQN / 32u] >> ((uint32_t)CHIP_RTC_IRQN % 32u)) & 1u);
    CHIP_RTC_ISR(); /* fires once, and disarms */
    CHECK(fired == 1u);
    CHECK(!(RTC->CR & ARMED));

    /* The handler runs in the middle of rtc_set(), and even arms again: the
     * registers must stay open until rtc_set() is done with them. */
    t = (struct rtc_time){2026u, 1u, 2u, 3u, 4u, 5u};
    for (rearm = 0; rearm <= 1u; rearm++) {
        CHECK(rtc_wake_after(5u, 2u, rearm_on_wake) == FW_OK);
        interrupt_now = 1;
        wpr_after_isr = 0xFFu;
        CHECK(rtc_set(&t) == FW_OK);
        CHECK(wpr_after_isr != 0xFFu);
        CHECK(RTC->WPR == 0xFFu);
    }
    CHECK(fired == 3u);

    /* rtc_init() after a reset: a wake-up that expired unheard is dropped, one
     * that is still to come is kept. */
#ifdef RTC_CR_WUTE
#if FW_RTC_VERSION == 1
#define EXPIRE(on) (HW(RTC->ISR) = (on) ? RTC_ISR_WUTF : 0u)
#else
#define EXPIRE(on) (HW(RTC->SR) = (on) ? RTC_SR_WUTF : 0u)
#endif
#else
#define EXPIRE(on) (HW(RTC->ISR) = (on) ? RTC_ISR_ALRAF : 0u)
#endif
    NVIC->ISER[IRQ_WORD] = 0u; /* memory does not forget the enable by itself */
    RTC->CR |= ARMED;
    EXPIRE(0);
    CHECK(rtc_init() == FW_OK);
    CHECK((RTC->CR & ARMED) == ARMED);
    EXPIRE(1);
    CHECK(rtc_init() == FW_OK);
    CHECK(!(RTC->CR & ARMED));
    /* With the line enabled the interrupt is on its way: hands off. */
    NVIC->ISER[IRQ_WORD] = IRQ_BIT;
    RTC->CR |= ARMED;
    EXPIRE(1);
    CHECK(rtc_init() == FW_OK);
    CHECK((RTC->CR & ARMED) == ARMED);

#ifdef RTC_CR_WUTE
    /* WUTR holds 16 bits: longer waits use the clock code that adds 65536. */
    static const struct {
        uint32_t seconds, wutr, wucksel;
    } wake[] = {{65536u, 65535u, 4u}, {65537u, 0u, 6u}, {70000u, 4463u, 6u},
                {RTC_WAKE_MAX, 20862u, 6u}, {10u, 9u, 4u}};
    for (uint32_t i = 0; i < FW_ARRAY_LEN(wake); i++) {
        CHECK(rtc_wake_after(wake[i].seconds, 2u) == FW_OK);
        CHECK(RTC->WUTR == wake[i].wutr);
        CHECK((RTC->CR & RTC_CR_WUCKSEL) == wake[i].wucksel);
    }
#else
    /* One second, with the tick about to come: it waits for it, and counts from
     * the new second. */
    HW(RTC->TR) = 0x000010u;
    HW(RTC->SSR) = 0u;
    sim_hw = tick_soon;
    CHECK(rtc_wake_after(1u, 2u) == FW_OK);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000012u));
    /* A clock that does not move. */
    sim_hw = ready;
    HW(RTC->SSR) = 0u;
    CHECK(rtc_wake_after(1u, 2u) == FW_ERR_TIMEOUT);
    CHECK(RTC->WPR == 0xFFu);
    /* Plenty of the second left: armed at once, and the caller's interrupt
     * mask comes back as it was, set or clear. */
    sim_hw = ready;
    HW(RTC->TR) = 0x000030u;
    HW(RTC->SSR) = 300u;
    sim_primask = 1u;
    CHECK(rtc_wake_after(1u, 2u) == FW_OK);
    CHECK(sim_primask == 1u);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000031u));
    sim_primask = 0u;
    CHECK(rtc_wake_after(2u, 2u) == FW_OK);
    CHECK(sim_primask == 0u);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000032u));
    CHECK(RTC->CR & RTC_CR_ALRAE);
    /* Setting the clock keeps what is left of a pending wake-up. */
    HW(RTC->ISR) = 0u;
    HW(RTC->TR) = 0x100000u;
    CHECK(rtc_wake_after(90u, 2u) == FW_OK);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x100130u));
    HW(RTC->TR) = 0x100020u; /* 70 s left */
    t = (struct rtc_time){2026u, 6u, 1u, 23u, 59u, 30u};
    CHECK(rtc_set(&t) == FW_OK);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000040u));
    CHECK((RTC->CR & ARMED) == ARMED);
    /* One that has fired, or none at all, is left alone. */
    EXPIRE(1);
    t.hour = 5u;
    CHECK(rtc_set(&t) == FW_OK);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000040u));
    EXPIRE(0);
    rtc_wake_cancel();
    HW(RTC->ISR) = 0u;
    CHECK(rtc_set(&t) == FW_OK);
    CHECK(RTC->ALRMAR == (RTC_ALRMAR_MSK4 | 0x000040u));
    CHECK(!(RTC->CR & ARMED));
#endif

    /* ---- alarm by date ------------------------------------------------- */
    sim_hw = ready;
    rtc_alarm_cancel();
    rtc_wake_cancel();
#if FW_RTC_VERSION == 1
#define ALARM_FLAG(on) (HW(RTC->ISR) = (on) ? RTC_ISR_ALRAF : 0u)
#else
#define ALARM_FLAG(on) (HW(RTC->SR) = (on) ? RTC_SR_ALRAF : 0u)
#endif
#define ALARM_CR (RTC_CR_ALRAE | RTC_CR_ALRAIE)
    struct rtc_time now_t = {2026u, 12u, 31u, 23u, 59u, 0u};
    struct rtc_time at = {2027u, 1u, 5u, 8u, 30u, 15u};
    CHECK(rtc_set(&now_t) == FW_OK);
    CHECK(rtc_alarm_at(&at, 3u, on_alarm) == FW_OK);
    /* Day of the month in DT/DU, then BCD time; every field compared. */
    CHECK(RTC->ALRMAR == (0x05u << RTC_ALRMAR_DU_Pos | 0x083015u));
    CHECK(!(RTC->ALRMAR & (RTC_ALRMAR_MSK4 | RTC_ALRMAR_WDSEL)));
    CHECK(RTC->ALRMASSR == 0u);
    CHECK((RTC->CR & ALARM_CR) == ALARM_CR);
    CHECK(RTC->WPR == 0xFFu);
    CHECK((NVIC->ISER[(uint32_t)CHIP_RTC_ALARM_IRQN / 32u] >>
           ((uint32_t)CHIP_RTC_ALARM_IRQN % 32u)) & 1u);
    ALARM_FLAG(1);
    ALARM_ISR(); /* fires once, and disarms */
    CHECK(alarm_fired_count == 1u);
    CHECK(!(RTC->CR & ALARM_CR));
    /* rtc_set() does not move an alarm that follows the calendar. */
    CHECK(rtc_alarm_at(&at, 3u, on_alarm) == FW_OK);
    now_t.hour = 1u;
    CHECK(rtc_set(&now_t) == FW_OK);
    CHECK(RTC->ALRMAR == (0x05u << RTC_ALRMAR_DU_Pos | 0x083015u));
    CHECK((RTC->CR & ALARM_CR) == ALARM_CR);
    rtc_alarm_cancel();
    CHECK(!(RTC->CR & ALARM_CR));
    /* Refused: no such date, in the past, under 2 s ahead, too far. */
    CHECK(rtc_set(&now_t) == FW_OK); /* 2026-12-31 01:59:00 */
    struct rtc_time bad = at;
    bad.month = 2u;
    bad.day = 30u;
    CHECK(rtc_alarm_at(&bad, 3u) == FW_ERR_RANGE);
    bad = (struct rtc_time){2026u, 12u, 31u, 1u, 58u, 59u};
    CHECK(rtc_alarm_at(&bad, 3u) == FW_ERR_RANGE); /* a minute ago */
    bad = (struct rtc_time){2026u, 12u, 30u, 23u, 0u, 0u};
    CHECK(rtc_alarm_at(&bad, 3u) == FW_ERR_RANGE); /* yesterday */
    bad = (struct rtc_time){2026u, 12u, 31u, 1u, 59u, 1u};
    CHECK(rtc_alarm_at(&bad, 3u) == FW_ERR_RANGE); /* one second ahead */
    bad.second = 2u;
    CHECK(rtc_alarm_at(&bad, 3u) == FW_OK);        /* two */
    CHECK(RTC->ALRMAR == (0x31u << RTC_ALRMAR_DU_Pos | 0x015902u));
    rtc_alarm_cancel();
    bad = (struct rtc_time){2027u, 1u, 27u, 23u, 59u, 59u};
    CHECK(rtc_alarm_at(&bad, 3u) == FW_OK);
    CHECK(RTC->ALRMAR == (0x27u << RTC_ALRMAR_DU_Pos | 0x235959u));
    bad = (struct rtc_time){2027u, 1u, 28u, 0u, 0u, 0u};
    CHECK(rtc_alarm_at(&bad, 3u) == FW_ERR_RANGE);
    CHECK(!(RTC->CR & ALARM_CR)); /* a refused call leaves nothing armed */
    /* Month lengths and leap years in the day count. */
    static const struct {
        struct rtc_time now, at;
        bool ok;
    } span[] = {
        {{2028u, 2u, 10u, 12u, 0u, 0u}, {2028u, 3u, 8u, 12u, 0u, 0u}, true},   /* 27 days */
        {{2028u, 2u, 10u, 12u, 0u, 0u}, {2028u, 3u, 9u, 12u, 0u, 0u}, false},  /* 28 */
        {{2027u, 2u, 10u, 12u, 0u, 0u}, {2027u, 3u, 9u, 12u, 0u, 0u}, true},   /* 27 */
        {{2027u, 2u, 10u, 12u, 0u, 0u}, {2027u, 3u, 10u, 12u, 0u, 0u}, false}, /* 28 */
        {{2027u, 12u, 31u, 12u, 0u, 0u}, {2028u, 1u, 27u, 0u, 0u, 0u}, true},
        {{2028u, 2u, 28u, 12u, 0u, 0u}, {2028u, 2u, 29u, 0u, 0u, 0u}, true},  /* leap day */
        {{2099u, 12u, 31u, 12u, 0u, 0u}, {2099u, 12u, 31u, 12u, 0u, 5u}, true},
        {{2026u, 1u, 1u, 12u, 0u, 0u}, {2025u, 12u, 31u, 12u, 0u, 5u}, false}, /* year 2025: past */
    };
    for (uint32_t i = 0; i < FW_ARRAY_LEN(span); i++) {
        CHECK(rtc_set(&span[i].now) == FW_OK);
        CHECK((rtc_alarm_at(&span[i].at, 3u) == FW_OK) == span[i].ok);
        rtc_alarm_cancel();
    }
    uint32_t wakes = fired, alarms = alarm_fired_count;
#ifdef RTC_CR_WUTE
    /* With a wake-up timer, both run side by side, each with its own handler. */
    CHECK(rtc_set(&now_t) == FW_OK);
    CHECK(rtc_alarm_at(&at, 3u, on_alarm) == FW_OK);
    CHECK(rtc_wake_after(10u, 3u, on_wake) == FW_OK);
    CHECK((RTC->CR & (ALARM_CR | RTC_CR_WUTE | RTC_CR_WUTIE)) ==
          (ALARM_CR | RTC_CR_WUTE | RTC_CR_WUTIE));
#if FW_RTC_VERSION == 1
    HW(RTC->ISR) = RTC_ISR_ALRAF;
#else
    HW(RTC->SR) = RTC_SR_ALRAF;
#endif
    ALARM_ISR(); /* only the alarm: the wake-up stays */
    CHECK(alarm_fired_count == alarms + 1u && fired == wakes);
    CHECK((RTC->CR & (RTC_CR_WUTE | RTC_CR_WUTIE)) == (RTC_CR_WUTE | RTC_CR_WUTIE));
    CHECK(!(RTC->CR & ALARM_CR));
    /* A wake-up replaced by another call leaves an armed alarm alone. */
    CHECK(rtc_alarm_at(&at, 3u, on_alarm) == FW_OK);
    CHECK(rtc_wake_after(20u, 3u, on_wake) == FW_OK);
    CHECK((RTC->CR & ALARM_CR) == ALARM_CR);
    rtc_wake_cancel();
    CHECK((RTC->CR & ALARM_CR) == ALARM_CR);
    rtc_alarm_cancel();
#else
    /* The F030's alarm is the wake-up's: each call replaces the other. */
    CHECK(rtc_set(&now_t) == FW_OK);
    CHECK(rtc_wake_after(30u, 3u, on_wake) == FW_OK);
    CHECK(rtc_alarm_at(&at, 3u, on_alarm) == FW_OK);
    CHECK(!(RTC->ALRMAR & RTC_ALRMAR_MSK4));
    CHECK(rtc_wake_after(30u, 3u, on_wake) == FW_OK);
    CHECK(RTC->ALRMAR & RTC_ALRMAR_MSK4);
    /* The ISR tells them apart by MSK4: a date alarm goes to its handler. */
    CHECK(rtc_alarm_at(&at, 3u, on_alarm) == FW_OK);
    alarms = alarm_fired_count;
    wakes = fired;
    ALARM_ISR();
    CHECK(alarm_fired_count == alarms + 1u && fired == wakes);
    CHECK(!(RTC->CR & ALARM_CR));
#endif
#if FW_RTC_VERSION == 1
    /* rtc_init() drops an alarm that went off while nobody listened. */
    NVIC->ISER[(uint32_t)CHIP_RTC_ALARM_IRQN / 32u] = 0u;
    CHECK(rtc_set(&now_t) == FW_OK);
    CHECK(rtc_alarm_at(&at, 3u) == FW_OK);
    NVIC->ISER[(uint32_t)CHIP_RTC_ALARM_IRQN / 32u] = 0u;
    ALARM_FLAG(1);
    CHECK(rtc_init() == FW_OK);
    CHECK(!(RTC->CR & ALARM_CR));
#else
    NVIC->ISER[(uint32_t)CHIP_RTC_ALARM_IRQN / 32u] = 0u;
    CHECK(rtc_set(&now_t) == FW_OK);
    CHECK(rtc_alarm_at(&at, 3u) == FW_OK);
    NVIC->ISER[(uint32_t)CHIP_RTC_ALARM_IRQN / 32u] = 0u;
    ALARM_FLAG(1);
    CHECK(rtc_init() == FW_OK);
    CHECK(!(RTC->CR & ALARM_CR));
#endif
    return 0;
}
