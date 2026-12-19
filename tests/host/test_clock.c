/* clock_init() of every family, run against ready flags that a timer signal
 * raises the way the hardware would (its waiting loops call nothing): from
 * reset, again with the PLL still driving the system (a Stop that was never
 * entered), and after a wake-up from Stop. selfcheck runs this again with other
 * CFG_SYSCLK_HZ values. */
#include <signal.h>
#include <sys/time.h>
#include <unistd.h>

#include "clock.h"
#include "sim.h"

#include "rcc.c"

/* The clock switch and main PLL bits, and the fewest flash wait states the
 * clock that replaces the PLL can do with. */
#if defined(STM32G564xx)
#define T_CFGR      RCC->CFGR1
#define T_SW        RCC_CFGR1_SYSSW
#define T_SW_POS    RCC_CFGR1_SYSSW_Pos
#define T_SWS       RCC_CFGR1_SYSSWS
#define T_SWS_POS   RCC_CFGR1_SYSSWS_Pos
#define T_PLLON     RCC_CR_PLL1ON
#define T_PLLRDY    RCC_CR_PLL1RDY
#define T_PLL       2u
#define T_LEAVE_WS  2 /* HSI, 64 MHz */
#else
#define T_CFGR      RCC->CFGR
#define T_SW        RCC_CFGR_SW
#define T_SW_POS    RCC_CFGR_SW_Pos
#define T_SWS       RCC_CFGR_SWS
#define T_SWS_POS   RCC_CFGR_SWS_Pos
#define T_PLLON     RCC_CR_PLLON
#define T_PLLRDY    RCC_CR_PLLRDY
#ifdef STM32L552xx
#define T_PLL       3u
#define T_LEAVE_WS  1 /* HSI16 in voltage range 2 */
#else
#define T_PLL       2u
#define T_LEAVE_WS  0
#endif
#endif

static volatile sig_atomic_t ticks, bad_leave;

/* Sets or clears `ready` to follow `on`. */
static void follow(volatile uint32_t *reg, uint32_t on, uint32_t ready)
{
    *reg = (*reg & on) ? (*reg | ready) : (*reg & ~ready);
}

static void hardware(int sig)
{
    (void)sig;
    if (++ticks > 10000) {
        static const char msg[] = "test_clock: clock_init() does not return\n";
        (void)!write(STDOUT_FILENO, msg, sizeof msg - 1u);
        _exit(1);
    }
    uint32_t sw = (T_CFGR & T_SW) >> T_SW_POS, sws = (T_CFGR & T_SWS) >> T_SWS_POS;
    if (sws == T_PLL && sw != T_PLL) {
        if ((int)((FLASH->ACR & FLASH_ACR_LATENCY) >> FLASH_ACR_LATENCY_Pos) < (int)T_LEAVE_WS) {
            bad_leave = 1;
        }
#if defined(STM32L552xx) && CLK_NEEDS_RANGE0
        if ((RCC->CFGR & RCC_CFGR_HPRE) == 0u) {
            bad_leave = 1; /* down from above 80 MHz without the /2 step */
        }
#endif
    }
#if defined(STM32L552xx) && CLK_USE_PLL
    /* HSI16 with no AHB prescaler needs a wait state (voltage range 2). */
    if (sws == 1u && (RCC->CFGR & RCC_CFGR_HPRE) == 0u && (FLASH->ACR & FLASH_ACR_LATENCY) == 0u) {
        bad_leave = 1;
    }
#endif
    T_CFGR = (T_CFGR & ~T_SWS) | (sw << T_SWS_POS);
    if (sw == T_PLL) {
        RCC->CR |= T_PLLON; /* cannot be switched off while it is in use */
    }
    follow(&RCC->CR, T_PLLON, T_PLLRDY);
    follow(&RCC->CR, RCC_CR_HSEON, RCC_CR_HSERDY);
    follow(&RCC->CR, RCC_CR_HSION, RCC_CR_HSIRDY);
#ifdef CFG_I2S_PLL_N
    follow(&RCC->CR, RCC_CR_PLLI2SON, RCC_CR_PLLI2SRDY);
#endif
#ifdef STM32G564xx
    RCC->CR |= RCC_CR_HSIDIVF;
    HW(PWR->VOSSR) = PWR_VOSSR_VOSRDY | PWR_VOSSR_ACTVOSRDY;
#endif
}

#define FIELD(reg, name) (((reg) & name##_Msk) >> name##_Pos)

static void run_clock_init(void)
{
    struct itimerval every = {.it_interval = {0, 200}, .it_value = {0, 200}};
    SystemCoreClock = 0u;
    ticks = 0;
    setitimer(ITIMER_REAL, &every, NULL);
    clock_init();
    setitimer(ITIMER_REAL, &(struct itimerval){0}, NULL);
    CHECK(!bad_leave);
    CHECK(SystemCoreClock == CFG_SYSCLK_HZ);
#if CFG_CLK_SRC == CLK_SRC_HSE
    CHECK(!!(RCC->CR & RCC_CR_HSEBYP) == !!BOARD_HSE_BYPASS); /* written before HSEON */
#endif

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
#elif defined(STM32G564xx)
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
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_WRHIGHFREQ) == 2u); /* VOS1: 137..205 MHz */
    CHECK(FIELD(RCC->CFGR2, RCC_CFGR2_PPRE1) == 4u); /* /2 */
    CHECK(FIELD(RCC->CCIPR5, RCC_CCIPR5_ADCDIV) == 1u);
#elif CFG_SYSCLK_HZ == 280000000u
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == 6u);
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_WRHIGHFREQ) == 3u);
    CHECK(FIELD(RCC->CFGR2, RCC_CFGR2_PPRE3) == 4u);
    CHECK(FIELD(RCC->CCIPR5, RCC_CCIPR5_ADCDIV) == 2u);
#endif
#endif
#else
    CHECK(FIELD(FLASH->ACR, FLASH_ACR_LATENCY) == CLK_FLASH_WS);
#if CLK_USE_PLL
    CHECK(FIELD(RCC->CFGR, RCC_CFGR_SWS) == T_PLL);
#endif
#endif
}

int main(void)
{
    struct sigaction on_alarm = {.sa_handler = hardware};
    sigaction(SIGALRM, &on_alarm, NULL);

    run_clock_init(); /* from reset */
    run_clock_init(); /* the PLL, if used, still drives the system */
    FLASH->ACR &= ~FLASH_ACR_LATENCY; /* as a slow PLL setting would have it */
    run_clock_init();

    /* Stop leaves the chip on an internal oscillator, with the PLL off. */
    T_CFGR &= ~(T_SW | T_SWS);
    RCC->CR &= ~(T_PLLON | T_PLLRDY);
    run_clock_init();

#ifdef CFG_I2S_PLL_N
    /* PLLI2S (F4): off, programmed, on; the divider of i2s.h assumes its output.
     * Asked again with the same setting it is left running. */
    struct itimerval every = {.it_interval = {0, 200}, .it_value = {0, 200}};
    ticks = 0;
    setitimer(ITIMER_REAL, &every, NULL);
    chip_i2s_pll_start();
    setitimer(ITIMER_REAL, &(struct itimerval){0}, NULL);
    CHECK(RCC->CR & RCC_CR_PLLI2SON);
    CHECK(FIELD(RCC->PLLI2SCFGR, RCC_PLLI2SCFGR_PLLI2SN) == CFG_I2S_PLL_N);
    CHECK(FIELD(RCC->PLLI2SCFGR, RCC_PLLI2SCFGR_PLLI2SR) == CFG_I2S_PLL_R);
    CHECK(!(RCC->CFGR & RCC_CFGR_I2SSRC));
#if !CLK_USE_PLL
    CHECK(FIELD(RCC->PLLCFGR, RCC_PLLCFGR_PLLM) == CFG_PLL_M); /* the divider PLLI2S shares */
#endif
    CHECK(CHIP_I2S_CLK_HZ == CLK_PLL_REF_HZ * CFG_I2S_PLL_N / CFG_I2S_PLL_R);
    chip_i2s_pll_start();
#endif
    return 0;
}
