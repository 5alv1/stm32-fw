/* power.c - Stop and Standby (see power.h). The registers differ between
 * families: CHIP_PWR_* in chip.h. */
#include "power.h"

#include "clock.h"

#if FW_WORLD != FW_WORLD_NS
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
    CHIP_PWR_CLEAR_WAKEUP();
    CHIP_PWR_SET_STOP();
    CHIP_PWR_BEFORE_STOP();
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
    __DSB();
    __WFI();
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;

    /* Stop leaves the chip on an internal oscillator. If the wait ended before
     * Stop was entered the PLL still runs, which clock_init() copes with. */
    clock_init();
    SysTick->CTRL |= tick;
    __set_PRIMASK(primask);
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
    CHIP_PWR_WAKEUP_ENABLE(pins);
    /* After enabling: that alone can set a wake-up flag. */
    CHIP_PWR_CLEAR_WAKEUP();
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
