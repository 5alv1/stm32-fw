/* clock_init() of the L5 and G5, run against ready flags that a timer signal
 * raises the way the hardware would (its waiting loops call nothing). selfcheck
 * runs this again with other CFG_SYSCLK_HZ values. */
#include <signal.h>
#include <sys/time.h>

#include "clock.h"
#include "sim.h"

#if defined(STM32L552xx) || defined(STM32G564xx)
#include "rcc.c"

/* Sets or clears `ready` to follow `on`. */
static void follow(volatile uint32_t *reg, uint32_t on, uint32_t ready)
{
    *reg = (*reg & on) ? (*reg | ready) : (*reg & ~ready);
}

static void hardware(int sig)
{
    (void)sig;
#ifdef STM32L552xx
    follow(&RCC->CR, RCC_CR_HSION, RCC_CR_HSIRDY);
    follow(&RCC->CR, RCC_CR_HSEON, RCC_CR_HSERDY);
    follow(&RCC->CR, RCC_CR_PLLON, RCC_CR_PLLRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SWS) |
                (((RCC->CFGR & RCC_CFGR_SW) >> RCC_CFGR_SW_Pos) << RCC_CFGR_SWS_Pos);
#else
    follow(&RCC->CR, RCC_CR_HSEON, RCC_CR_HSERDY);
    follow(&RCC->CR, RCC_CR_PLL1ON, RCC_CR_PLL1RDY);
    RCC->CR |= RCC_CR_HSIDIVF;
    HW(PWR->VOSSR) = PWR_VOSSR_VOSRDY | PWR_VOSSR_ACTVOSRDY;
    RCC->CFGR1 = (RCC->CFGR1 & ~RCC_CFGR1_SYSSWS) |
                 (((RCC->CFGR1 & RCC_CFGR1_SYSSW) >> RCC_CFGR1_SYSSW_Pos) << RCC_CFGR1_SYSSWS_Pos);
#endif
}

#define FIELD(reg, name) (((reg) & name##_Msk) >> name##_Pos)

int main(void)
{
    struct itimerval every = {.it_interval = {0, 200}, .it_value = {0, 200}};
    struct sigaction on_alarm = {.sa_handler = hardware};
    sigaction(SIGALRM, &on_alarm, NULL);
    setitimer(ITIMER_REAL, &every, NULL);

    clock_init();
    setitimer(ITIMER_REAL, &(struct itimerval){0}, NULL);
    CHECK(SystemCoreClock == CFG_SYSCLK_HZ);

#ifdef STM32L552xx
#if CLK_NEEDS_RANGE1
    CHECK(FIELD(PWR->CR1, PWR_CR1_VOS) == (CFG_SYSCLK_HZ > 80000000u ? 0u : 1u));
#endif
    /* ST's table, per voltage range. */
#if CFG_SYSCLK_HZ == 16000000u
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 1u);
#elif CFG_SYSCLK_HZ == 24000000u
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 2u);
#elif CFG_SYSCLK_HZ == 80000000u
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 3u);
#elif CFG_SYSCLK_HZ == 110000000u
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 5u);
#endif
    CHECK(FIELD(RCC->CFGR, RCC_CFGR_HPRE) == 0u); /* the /2 step was undone */
#if CLK_USE_PLL
    CHECK(FIELD(RCC->CFGR, RCC_CFGR_SWS) == 3u);
    CHECK(CLK_SRC_HZ / (FIELD(RCC->PLLCFGR, RCC_PLLCFGR_PLLM) + 1u) *
              FIELD(RCC->PLLCFGR, RCC_PLLCFGR_PLLN) /
              (2u * (FIELD(RCC->PLLCFGR, RCC_PLLCFGR_PLLR) + 1u)) ==
          CFG_SYSCLK_HZ);
#endif
#else
#if CLK_USE_PLL
    CHECK(FIELD(RCC->CFGR1, RCC_CFGR1_SYSSWS) == 2u);
    CHECK(CLK_SRC_HZ / FIELD(RCC->PLL1CFGR, RCC_PLL1CFGR_PLL1M) *
              (FIELD(RCC->PLL1DIVR, RCC_PLL1DIVR_PLL1N) + 1u) /
              (FIELD(RCC->PLL1DIVR, RCC_PLL1DIVR_PLL1P) + 1u) ==
          CFG_SYSCLK_HZ);
    CHECK(RCC->PLL1CFGR & RCC_PLL1CFGR_PLL1PEN);
    CHECK(FIELD(PWR->VOSCR, PWR_VOSCR_VOS) == (CFG_SYSCLK_HZ > 220000000u ? 3u : 2u));
#if CFG_SYSCLK_HZ == 160000000u /* ST's tables, at two points */
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 4u);
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_WRHIGHFREQ) == 1u);
    CHECK(FIELD(RCC->CFGR2, RCC_CFGR2_PPRE1) == 4u); /* /2 */
    CHECK(FIELD(RCC->CCIPR5, RCC_CCIPR5_ADCDIV) == 1u);
#elif CFG_SYSCLK_HZ == 280000000u
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 6u);
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_WRHIGHFREQ) == 3u);
    CHECK(FIELD(RCC->CFGR2, RCC_CFGR2_PPRE3) == 4u);
    CHECK(FIELD(RCC->CCIPR5, RCC_CCIPR5_ADCDIV) == 2u);
#endif
#endif
#endif
    return 0;
}
#else
int main(void)
{
    return 0;
}
#endif
