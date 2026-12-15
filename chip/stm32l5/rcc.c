/* chip/stm32l5/rcc.c - program the values chip.h derived.
 * With TrustZone this runs in the secure image only; the non-secure image
 * uses the same compile-time frequencies without touching RCC. */
#include "clock.h"
#include "status.h"

#define WAIT(cond)    \
    while (!(cond)) { \
    }

/* RCC_CFGR SW/SWS and RCC_PLLCFGR PLLSRC encodings on L5. */
#define SW_HSI     1u
#define SW_HSE     2u
#define SW_PLL     3u
#define PLLSRC_MSI 1u
#define PLLSRC_HSI 2u
#define PLLSRC_HSE 3u
/* RCC_CFGR HPRE: AHB prescaler /2. */
#define HPRE_DIV2  8u

#if CLK_USE_PLL
/* While the PLL is being set up the core can be on HSI16 without a prescaler
 * (second run), which needs a wait state even if the final clock does not. */
#define SWITCH_WS (CLK_FLASH_WS > 0u ? CLK_FLASH_WS : 1u)

/* clock_init() also runs after a Stop that was never entered (an interrupt was
 * already pending), with the PLL still driving the system. A PLL in use cannot
 * be switched off or reprogrammed, so move to HSI first. */
static void leave_pll(void)
{
    if (((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) != SW_PLL) {
        return;
    }
    /* HSI16 needs one wait state in voltage range 2. */
    if ((FLASH->ACR & FLASH_ACR_LATENCY) == 0u) {
        FLASH->ACR |= 1u << FLASH_ACR_LATENCY_Pos;
        WAIT((FLASH->ACR & FLASH_ACR_LATENCY) != 0u);
    }
    RCC->CR |= RCC_CR_HSION;
    WAIT(RCC->CR & RCC_CR_HSIRDY);
    /* Coming down from above 80 MHz also goes through HCLK = SYSCLK / 2;
     * clock_init() sets the AHB prescaler again. */
    if ((RCC->CFGR & RCC_CFGR_HPRE) == 0u) {
        RCC->CFGR |= HPRE_DIV2 << RCC_CFGR_HPRE_Pos;
    }
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_HSI << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_HSI);
}
#else
#define SWITCH_WS CLK_FLASH_WS
#endif

static void set_latency(uint32_t ws)
{
    FLASH->ACR = (FLASH->ACR & ~FLASH_ACR_LATENCY) | (ws << FLASH_ACR_LATENCY_Pos);
    WAIT((FLASH->ACR & FLASH_ACR_LATENCY) == (ws << FLASH_ACR_LATENCY_Pos));
}

void clock_init(void)
{
#if CLK_USE_PLL
    leave_pll();
#endif

    RCC->APB1ENR1 |= RCC_APB1ENR1_PWREN;
    (void)RCC->APB1ENR1;
#if CLK_NEEDS_RANGE1
    /* VOS 0 = range 0, 1 = range 1. */
    PWR->CR1 = (PWR->CR1 & ~PWR_CR1_VOS) | ((CLK_NEEDS_RANGE0 ? 0u : 1u) << PWR_CR1_VOS_Pos);
    WAIT(!(PWR->SR2 & PWR_SR2_VOSF));
#endif

#if CFG_CLK_SRC == CLK_SRC_HSI
    RCC->CR |= RCC_CR_HSION;
    WAIT(RCC->CR & RCC_CR_HSIRDY);
#elif CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_BYPASS
    /* HSEBYP can be written only while HSE is off: its own write, first. */
    RCC->CR |= RCC_CR_HSEBYP;
#endif
    RCC->CR |= RCC_CR_HSEON;
    WAIT(RCC->CR & RCC_CR_HSERDY);
#endif

    set_latency(SWITCH_WS);

    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2)) |
                (CLK_PPRE_BITS(APB1_DIV) << RCC_CFGR_PPRE1_Pos) |
                (CLK_PPRE_BITS(APB2_DIV) << RCC_CFGR_PPRE2_Pos);
#if CLK_NEEDS_RANGE0
    /* Above 80 MHz the switch goes through HCLK = SYSCLK / 2. */
    RCC->CFGR |= HPRE_DIV2 << RCC_CFGR_HPRE_Pos;
#endif

#if CLK_USE_PLL
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT(!(RCC->CR & RCC_CR_PLLRDY));
    RCC->PLLCFGR = ((CFG_CLK_SRC == CLK_SRC_HSE   ? PLLSRC_HSE
                     : CFG_CLK_SRC == CLK_SRC_HSI ? PLLSRC_HSI
                                                  : PLLSRC_MSI)
                    << RCC_PLLCFGR_PLLSRC_Pos) |
                   ((CFG_PLL_M - 1u) << RCC_PLLCFGR_PLLM_Pos) | (CFG_PLL_N << RCC_PLLCFGR_PLLN_Pos) |
                   ((CFG_PLL_R / 2u - 1u) << RCC_PLLCFGR_PLLR_Pos) | RCC_PLLCFGR_PLLREN;
    RCC->CR |= RCC_CR_PLLON;
    WAIT(RCC->CR & RCC_CR_PLLRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_PLL << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_PLL);
#if CLK_NEEDS_RANGE0
    fw_delay_us(1u);
    RCC->CFGR &= ~RCC_CFGR_HPRE;
#endif
    set_latency(CLK_FLASH_WS);
#elif CFG_CLK_SRC == CLK_SRC_HSI
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_HSI << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_HSI);
#elif CFG_CLK_SRC == CLK_SRC_HSE
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_HSE << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_HSE);
#endif

    SystemCoreClock = HCLK_HZ;
}
