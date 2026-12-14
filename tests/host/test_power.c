/* Stop and Standby (drivers/power.c). */
#include <setjmp.h>

#include "clock.h"
#include "power.h"
#include "sim.h"

static uint32_t clock_inits, sleeps;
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

    sim_wfi = in_standby;
    SysTick->CTRL = SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
    if (!setjmp(asleep)) {
        pwr_standby(PWR_WKUP(1));
    }
    return 0;
}
