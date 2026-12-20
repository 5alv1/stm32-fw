/* power.c - Stop and Standby (see power.h). The registers differ between
 * families: CHIP_PWR_* in chip.h. */
#include "power.h"

#include "clock.h"
#include "rtc.h"

#if FW_WORLD != FW_WORLD_NS
#if FW_RTC_VERSION == 1
#include "rtc_v1.h"
#else
#include "rtc_v2.h"
#endif

/* The manuals make a clear RTC flag a condition for entering Stop (RM0360,
 * RM0368; an F030R8 stopped with it set all the same). A wake-up armed before a
 * reset can run out with no handler to clear it. */
static void drop_unhandled_wakeup(void)
{
    /* First: on G0, L5 and G5 the RTC's registers have a clock gate, off after a reset. */
    CHIP_RTC_UNLOCK_BACKUP();
    bool wake = (RTC->CR & RTC_LL_WAKE_IE) && RTC_LL_WAKE_EXPIRED() &&
                !NVIC_GetEnableIRQ(CHIP_RTC_IRQN);
#ifdef RTC_CR_WUTE
    /* Alarm A (rtc_alarm_at) is a source of its own where there is a wake-up timer. */
    bool alarm = (RTC->CR & RTC_CR_ALRAIE) && RTC_LL_ALARM_FLAG() &&
                 !NVIC_GetEnableIRQ(CHIP_RTC_ALARM_IRQN);
#else
    const bool alarm = false;
#endif
    if (!wake && !alarm) {
        return;
    }
    /* Off altogether: the wake-up timer reloads and would set the flag again. */
    RTC->WPR = 0xCAu;
    RTC->WPR = 0x53u;
#if FW_RTC_VERSION == 1 && !defined(RTC_CR_WUTE)
    RTC->CR &= ~(RTC_CR_ALRAE | RTC_CR_ALRAIE);
    RTC_LL_CLEAR_ALARM();
#else
    if (wake) {
        RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
        RTC_LL_CLEAR_WAKEUP();
    }
    if (alarm) {
        RTC->CR &= ~(RTC_CR_ALRAE | RTC_CR_ALRAIE);
        RTC_LL_CLEAR_ALARM();
    }
#endif
    RTC->WPR = 0xFFu;
    CHIP_RTC_EXTI_CLEAR();
#ifdef CHIP_RTC_ALARM_EXTI_CLEAR
    CHIP_RTC_ALARM_EXTI_CLEAR();
#endif
    NVIC_ClearPendingIRQ(CHIP_RTC_IRQN);
    NVIC_ClearPendingIRQ(CHIP_RTC_ALARM_IRQN);
}

#ifdef CHIP_PWR_STOP_FROM_RAM
/* The wait and the first instructions after it run from RAM: fetched from
 * flash straight after the wake-up they arrived corrupted (F030: HardFault in
 * the middle of an instruction, depending on where the code happened to lie). */
#ifdef __APPLE__ /* host tests on macOS: Mach-O wants "segment,section" */
#define STOP_WAIT_SECTION "__TEXT,__ramfunc,regular,pure_instructions"
#else
#define STOP_WAIT_SECTION ".ramfunc"
#endif
__attribute__((section(STOP_WAIT_SECTION), noinline)) static void stop_wait(void)
{
    __DSB();
    __WFI();
    __NOP();
    __NOP();
    __ISB();
}
#else
static void stop_wait(void)
{
    __DSB();
    __WFI();
}
#endif

void pwr_stop(void)
{
    /* With interrupts masked, a pending one still ends WFI, but its handler
     * runs only after the clocks are back. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    /* A tick that arrives now would end the wait at once. */
    uint32_t tick = SysTick->CTRL & SysTick_CTRL_TICKINT_Msk;
    SysTick->CTRL &= ~SysTick_CTRL_TICKINT_Msk;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;

    CHIP_PWR_CLK_ENABLE();
    drop_unhandled_wakeup();
    CHIP_PWR_CLEAR_WAKEUP();
    CHIP_PWR_SET_STOP();
    CHIP_PWR_BEFORE_STOP();
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
    stop_wait();
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;

    /* Stop leaves the chip on an internal oscillator. If the wait ended before
     * Stop was entered the PLL still runs, which clock_init() copes with. */
    clock_init();
    SysTick->CTRL |= tick;
    __set_PRIMASK(primask);
}
#endif

#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
#include "rtc_v1.h"

static void rtc_wake_ie(uint32_t clear, uint32_t set)
{
    CHIP_RTC_UNLOCK_BACKUP();
    RTC->WPR = 0xCAu;
    RTC->WPR = 0x53u;
    RTC->CR = (RTC->CR & ~clear) | set;
    RTC->WPR = 0xFFu;
}
#endif

void pwr_standby_enter(uint32_t pins)
{
    __disable_irq();
    /* A pending interrupt ends WFI at once and, masked, stays pending: the chip
     * would never power down. Silence them all; Standby is left by a reset, and
     * its wake-up sources do not go through the NVIC. In a TrustZone non-secure
     * image this reaches that world's interrupts, the only ones it uses. */
    SysTick->CTRL = 0u;
    for (size_t i = 0; i < FW_ARRAY_LEN(NVIC->ICER); i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
    CHIP_PWR_CLK_ENABLE();
#ifdef CHIP_PWR_CLEAR_BEFORE_ENABLE
    /* F0, F4 (errata): sources off, flags cleared, sources on. A source that
     * is high while the flag is cleared would mask later edges. The RTC is a
     * source too, for as long as its flag and interrupt enable are both set. */
    uint32_t rtc_ie = RTC->CR & RTC_LL_IE_ALL;
    if (rtc_ie) {
        rtc_wake_ie(rtc_ie, 0u);
    }
    CHIP_PWR_WAKEUP_DISABLE(CHIP_WAKEUP_PINS);
    CHIP_PWR_CLEAR_WAKEUP();
    CHIP_PWR_WAKEUP_ENABLE(pins);
    if (rtc_ie) {
        if (RTC_LL_FIRED(rtc_ie)) {
            /* It ran out before we got here: waking is a reset, so reset. */
            RTC_LL_CLEAR_FIRED();
            NVIC_SystemReset();
        }
        rtc_wake_ie(0u, rtc_ie);
    }
#else
    /* L5, G0, G5 (ES0418 2.2.2): enabling a pin can itself set its flag, so the
     * flags are cleared after it. The enables survive Standby: pins of an
     * earlier call go off first. */
    CHIP_PWR_WAKEUP_DISABLE(CHIP_WAKEUP_PINS & ~(uint32_t)(pins));
    CHIP_PWR_WAKEUP_ENABLE(pins);
    CHIP_PWR_CLEAR_WAKEUP();
#endif
    CHIP_PWR_SET_STANDBY();
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
    for (;;) {
        __DSB();
        __WFI();
    }
}

bool pwr_woke_from_standby(void)
{
    CHIP_PWR_CLK_ENABLE();
    bool woke = CHIP_PWR_WOKE_STANDBY();
    if (woke) {
        CHIP_PWR_CLEAR_STANDBY();
    }
    return woke;
}
