/* chip/stm32f0/rcc.c - program the values chip.h derived. */
#include "clock.h"

#define WAIT(cond)    \
    while (!(cond)) { \
    }

void clock_init(void)
{
#if CFG_CLK_SRC == CLK_SRC_HSE
    RCC->CR |= RCC_CR_HSEON | (BOARD_HSE_BYPASS ? RCC_CR_HSEBYP : 0u);
    WAIT(RCC->CR & RCC_CR_HSERDY);
#endif

    FLASH->ACR = FLASH_ACR_PRFTBE | CLK_FLASH_WS;
    WAIT((FLASH->ACR & FLASH_ACR_LATENCY) == CLK_FLASH_WS);

    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE)) |
                (CLK_PPRE_BITS(APB1_DIV) << RCC_CFGR_PPRE_Pos);

#if CLK_USE_PLL
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT(!(RCC->CR & RCC_CR_PLLRDY));
#if CFG_CLK_SRC == CLK_SRC_HSE
    RCC->CFGR2 = (CFG_PLL_PREDIV - 1u) & RCC_CFGR2_PREDIV;
#endif
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_PLLMUL | RCC_CFGR_PLLSRC)) |
                ((CFG_PLL_MUL - 2u) << RCC_CFGR_PLLMUL_Pos) |
                (CFG_CLK_SRC == CLK_SRC_HSE ? RCC_CFGR_PLLSRC_HSE_PREDIV : RCC_CFGR_PLLSRC_HSI_DIV2);
    RCC->CR |= RCC_CR_PLLON;
    WAIT(RCC->CR & RCC_CR_PLLRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    WAIT((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_PLL);
#elif CFG_CLK_SRC == CLK_SRC_HSE
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_HSE;
    WAIT((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_HSE);
#endif

    SystemCoreClock = HCLK_HZ;
}
