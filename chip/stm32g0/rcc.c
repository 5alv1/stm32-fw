/* chip/stm32g0/rcc.c - program the values chip.h derived. */
#include "clock.h"

#define WAIT(cond)    \
    while (!(cond)) { \
    }

/* RCC_CFGR SW/SWS encoding on G0. */
#define SW_HSI 0u
#define SW_HSE 1u
#define SW_PLL 2u
/* RCC_PLLCFGR PLLSRC encoding on G0. */
#define PLLSRC_HSI 2u
#define PLLSRC_HSE 3u

#if CLK_USE_PLL
/* clock_init() also runs after a Stop that was never entered (an interrupt was
 * already pending), with the PLL still driving the system. A PLL in use cannot
 * be switched off or reprogrammed, so move to HSI first. */
static void leave_pll(void)
{
    if (((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) != SW_PLL) {
        return;
    }
    RCC->CR |= RCC_CR_HSION;
    WAIT(RCC->CR & RCC_CR_HSIRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_HSI << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_HSI);
}
#endif

void clock_init(void)
{
#if CLK_USE_PLL
    leave_pll();
#endif

#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_BYPASS
    /* HSEBYP can be written only while HSE is off: its own write, first. */
    RCC->CR |= RCC_CR_HSEBYP;
#endif
    RCC->CR |= RCC_CR_HSEON;
    WAIT(RCC->CR & RCC_CR_HSERDY);
#endif

    FLASH->ACR = (FLASH->ACR & ~FLASH_ACR_LATENCY) | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN |
                 (CLK_FLASH_WS << FLASH_ACR_LATENCY_Pos);
    WAIT((FLASH->ACR & FLASH_ACR_LATENCY) == (CLK_FLASH_WS << FLASH_ACR_LATENCY_Pos));

    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE)) |
                (CLK_PPRE_BITS(APB1_DIV) << RCC_CFGR_PPRE_Pos);

#if CLK_USE_PLL
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT(!(RCC->CR & RCC_CR_PLLRDY));
    RCC->PLLCFGR = ((CFG_CLK_SRC == CLK_SRC_HSE ? PLLSRC_HSE : PLLSRC_HSI) << RCC_PLLCFGR_PLLSRC_Pos) |
                   ((CFG_PLL_M - 1u) << RCC_PLLCFGR_PLLM_Pos) | (CFG_PLL_N << RCC_PLLCFGR_PLLN_Pos) |
                   ((CFG_PLL_R - 1u) << RCC_PLLCFGR_PLLR_Pos) | RCC_PLLCFGR_PLLREN;
    RCC->CR |= RCC_CR_PLLON;
    WAIT(RCC->CR & RCC_CR_PLLRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_PLL << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_PLL);
#elif CFG_CLK_SRC == CLK_SRC_HSE
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (SW_HSE << RCC_CFGR_SW_Pos);
    WAIT(((RCC->CFGR & RCC_CFGR_SWS) >> RCC_CFGR_SWS_Pos) == SW_HSE);
#endif

    SystemCoreClock = HCLK_HZ;
}
