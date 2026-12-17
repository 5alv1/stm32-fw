/* Stop and Standby (drivers/power.c). */
#include <setjmp.h>

#include "clock.h"
#include "power.h"
#include "sim.h"

static uint32_t clock_inits, sleeps;

/* The order of the Standby entry steps (drivers/power.c). The driver's source
 * is compiled a second time here, with its wake-up macros wrapped to log
 * themselves, because memory at the registers cannot tell what came first. */
static char trace[8];
static unsigned trace_len;
static void note(char c)
{
    if (trace_len < sizeof trace - 1u) {
        trace[trace_len++] = c;
    }
}
#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
#ifdef PWR_CSR_EWUP1
#define EWUP_BITS (PWR_CSR_EWUP1 | PWR_CSR_EWUP2)
#define EWUP_PIN1 PWR_CSR_EWUP1
#else
#define EWUP_BITS PWR_CSR_EWUP
#define EWUP_PIN1 PWR_CSR_EWUP
#endif
static uint32_t sources_at_clear;
static void ev_disable(uint32_t m) { note('D'); CHIP_PWR_WAKEUP_DISABLE(m); }
#endif
static void ev_enable(uint32_t m) { note('E'); CHIP_PWR_WAKEUP_ENABLE(m); }
static void ev_clear(void)
{
    note('C');
#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
    sources_at_clear = PWR->CSR & EWUP_BITS;
#endif
    CHIP_PWR_CLEAR_WAKEUP();
}
#undef CHIP_PWR_WAKEUP_ENABLE
#define CHIP_PWR_WAKEUP_ENABLE(m) ev_enable(m)
#undef CHIP_PWR_CLEAR_WAKEUP
#define CHIP_PWR_CLEAR_WAKEUP() ev_clear()
#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
#undef CHIP_PWR_WAKEUP_DISABLE
#define CHIP_PWR_WAKEUP_DISABLE(m) ev_disable(m)
#endif
#define pwr_stop traced_stop
#define pwr_standby_enter traced_standby_enter
#define pwr_woke_from_standby traced_woke_from_standby
#include "../../drivers/power.c"
#undef pwr_stop
#undef pwr_standby_enter
#undef pwr_woke_from_standby

static jmp_buf asleep;

void clock_init(void)
{
    clock_inits++;
}

static void in_stop(void)
{
    sleeps++;
    CHECK(SCB->SCR & SCB_SCR_SLEEPDEEP_Msk);
    CHECK(!(SysTick->CTRL & SysTick_CTRL_TICKINT_Msk));
    CHECK(sim_primask == 1u);
    CHECK(clock_inits == 0u);
#ifdef STM32G564xx
    /* The wake-up clock is HSI at 64 MHz, faster than a slow PLL setting. */
    CHECK((FLASH->ACR & FLASH_ACR_LATENCY) >= (2u << FLASH_ACR_LATENCY_Pos));
#endif
}

static int in_standby_seen;
static void in_standby(void)
{
    CHECK(SCB->SCR & SCB_SCR_SLEEPDEEP_Msk);
    CHECK(sim_primask == 1u);
    /* Nothing may be left that could end the wait. */
    CHECK(SysTick->CTRL == 0u);
    CHECK(SCB->ICSR == (SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk));
    for (size_t i = 0; i < FW_ARRAY_LEN(NVIC->ICER); i++) {
        CHECK(NVIC->ICER[i] == 0xFFFFFFFFu);
        CHECK(NVIC->ICPR[i] == 0xFFFFFFFFu);
    }
    in_standby_seen = 1;
    longjmp(asleep, 1); /* real hardware only comes back through a reset */
}

int main(void)
{
    SysTick->CTRL = SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;

    sim_wfi = in_stop;
#ifdef STM32G564xx
    FLASH->ACR = 0u; /* no wait states, as with a PLL setting of 32 MHz */
#endif
    pwr_stop();
    CHECK(sleeps == 1u);
    CHECK(clock_inits == 1u);
    CHECK(!(SCB->SCR & SCB_SCR_SLEEPDEEP_Msk));
    CHECK(SysTick->CTRL & SysTick_CTRL_TICKINT_Msk);
    CHECK(sim_primask == 0u);

    /* A caller that had interrupts masked gets them back masked. */
    __disable_irq();
    clock_inits = 0;
    pwr_stop();
    CHECK(sim_primask == 1u);
    __enable_irq();

    /* A wake-up that ran out with no handler would keep the chip from stopping. */
    {
#if FW_RTC_VERSION == 1
#ifdef RTC_CR_WUTE
        const uint32_t flag = RTC_ISR_WUTF;
#else
        const uint32_t flag = RTC_ISR_ALRAF;
#endif
        HW(RTC->ISR) = flag;
        clock_inits = 0;
        pwr_stop();
        CHECK(RTC->ISR & flag); /* not armed: none of our business */
        RTC->CR |= RTC_LL_WAKE_IE;
        clock_inits = 0;
        pwr_stop();
        CHECK(!(RTC->ISR & flag));
        HW(RTC->ISR) = 0;
#else
        HW(RTC->SR) = RTC_SR_WUTF;
        HW(RTC->SCR) = 0;
        clock_inits = 0;
        pwr_stop();
        CHECK(RTC->SCR == 0u); /* not armed: none of our business */
        RTC->CR |= RTC_LL_WAKE_IE;
        clock_inits = 0;
        pwr_stop();
        CHECK(RTC->SCR == RTC_SCR_CWUTF);
        HW(RTC->SR) = 0;
#endif
        CHECK(!(RTC->CR & RTC_LL_WAKE_IE)); /* disarmed, not just cleared */
        RTC->CR = 0;
        /* The RTC is looked at only with its registers' clock on. */
#if defined(STM32G071xx)
        RCC->APBENR1 &= ~RCC_APBENR1_RTCAPBEN;
        clock_inits = 0;
        pwr_stop();
        CHECK(RCC->APBENR1 & RCC_APBENR1_RTCAPBEN);
#elif defined(STM32L552xx)
        RCC->APB1ENR1 &= ~RCC_APB1ENR1_RTCAPBEN;
        clock_inits = 0;
        pwr_stop();
        CHECK(RCC->APB1ENR1 & RCC_APB1ENR1_RTCAPBEN);
#elif defined(STM32G564xx)
        RCC->APB3ENR &= ~RCC_APB3ENR_RTCAPBEN;
        clock_inits = 0;
        pwr_stop();
        CHECK(RCC->APB3ENR & RCC_APB3ENR_RTCAPBEN);
#endif
        clock_inits = 0;
    }

    sim_wfi = in_standby;
    SysTick->CTRL = SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
    if (!setjmp(asleep)) {
        pwr_standby(PWR_WKUP(1));
    }
    CHECK(in_standby_seen);

    /* The order of the steps: F0 and F4 clear the flag with the sources off and
     * enable them afterwards (ES0219 2.1.1, ES0182 2.2.6, ES0287 2.2.4); the
     * others enable first, because that alone can set a flag (ES0418 2.2.2). */
    trace_len = 0;
    trace[0] = 0;
#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
    PWR->CSR |= EWUP_BITS; /* left on by an earlier call */
#elif defined(STM32G564xx)
    PWR->WUCR |= 2u;
#else
    PWR->CR3 |= 2u; /* WKUP2, left on by an earlier call */
#endif
    sim_wfi = in_standby;
    SysTick->CTRL = SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
    in_standby_seen = 0;
    if (!setjmp(asleep)) {
        traced_standby_enter(PWR_WKUP(1));
    }
    CHECK(in_standby_seen);
#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
    CHECK(trace_len == 3u && trace[0] == 'D' && trace[1] == 'C' && trace[2] == 'E');
    CHECK(sources_at_clear == 0u);
    CHECK(PWR->CSR & EWUP_PIN1); /* WKUP1 is on again, WKUP2 is off */
    CHECK(!(PWR->CSR & EWUP_BITS & ~EWUP_PIN1));
#else
    CHECK(trace_len == 2u && trace[0] == 'E' && trace[1] == 'C');
#ifdef STM32G564xx
    CHECK((PWR->WUCR & CHIP_WAKEUP_PINS) == PWR_WKUP(1));
#else
    CHECK((PWR->CR3 & CHIP_WAKEUP_PINS) == PWR_WKUP(1));
#endif
#endif
    return 0;
}
