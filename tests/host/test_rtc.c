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
static uint32_t fired;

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
    return 0;
}
