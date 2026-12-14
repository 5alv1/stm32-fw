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

/* What the hardware reports once asked: oscillator running, registers open. */
static void ready(void)
{
    HW(CHIP_RTC_LSI_REG) |= CHIP_RTC_LSIRDY;
#if FW_RTC_VERSION == 1
    HW(RTC->ISR) |= RTC_ISR_INITF | RTC_ISR_ALRAWF | RTC_ISR_WUTWF_OR_0;
#else
    HW(RTC->ICSR) |= RTC_ICSR_INITF | RTC_ICSR_WUTWF;
#endif
}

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
    CHECK(!(RTC->CR & (RTC_CR_ALRAE | RTC_CR_ALRAIE)));
    return 0;
}
