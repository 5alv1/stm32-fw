/* chip/stm32f4/rcc.c - program the values chip.h derived. */
#include "clock.h"

#define WAIT(cond)    \
    while (!(cond)) { \
    }

#if CLK_USE_PLL
/* clock_init() also runs after a Stop that was never entered (an interrupt was
 * already pending), with the PLL still driving the system. A PLL in use cannot
 * be switched off or reprogrammed, so move to HSI first. */
static void leave_pll(void)
{
    if ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
        return;
    }
    RCC->CR |= RCC_CR_HSION;
    WAIT(RCC->CR & RCC_CR_HSIRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_HSI;
    WAIT((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_HSI);
    /* Off here: the voltage scale below can only change without it. */
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT(!(RCC->CR & RCC_CR_PLLRDY));
}
#endif

void clock_init(void)
{
#if CLK_USE_PLL
    leave_pll();
#endif

    /* Voltage scaling first: it decides the maximum frequency.
     * Scale 2 is enough up to 84 MHz; scale 1 above that (F411/F446...). */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
#if HCLK_HZ > 84000000u
    PWR->CR |= PWR_CR_VOS;
#else
    PWR->CR = (PWR->CR & ~PWR_CR_VOS) | PWR_CR_VOS_1;
#endif

#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_BYPASS
    /* HSEBYP can be written only while HSE is off: its own write, first. */
    RCC->CR |= RCC_CR_HSEBYP;
#endif
    RCC->CR |= RCC_CR_HSEON;
    WAIT(RCC->CR & RCC_CR_HSERDY);
#endif

    /* More wait states before speeding up, never after. */
    FLASH->ACR = FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN | (CLK_FLASH_WS << FLASH_ACR_LATENCY_Pos);
    WAIT((FLASH->ACR & FLASH_ACR_LATENCY) == (CLK_FLASH_WS << FLASH_ACR_LATENCY_Pos));

    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2)) |
                (CLK_PPRE_BITS(APB1_DIV) << RCC_CFGR_PPRE1_Pos) |
                (CLK_PPRE_BITS(APB2_DIV) << RCC_CFGR_PPRE2_Pos);

#if CLK_USE_PLL
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT(!(RCC->CR & RCC_CR_PLLRDY));
    RCC->PLLCFGR = (CFG_PLL_M << RCC_PLLCFGR_PLLM_Pos) | (CFG_PLL_N << RCC_PLLCFGR_PLLN_Pos) |
                   ((CFG_PLL_P / 2u - 1u) << RCC_PLLCFGR_PLLP_Pos) |
                   (CFG_PLL_Q << RCC_PLLCFGR_PLLQ_Pos) |
                   (CFG_CLK_SRC == CLK_SRC_HSE ? RCC_PLLCFGR_PLLSRC_HSE : RCC_PLLCFGR_PLLSRC_HSI);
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

/* PLLI2S for the I2S kernel clock (chip.h: CFG_I2S_PLL_N/R). It shares the
 * main PLL's source and PLLM; clock_init() has set them when it uses the PLL,
 * otherwise they are written here, with the main PLL off. As in HAL_RCCEx_
 * PeriphCLKConfig: PLLI2S off, PLLI2SCFGR, on, wait for PLLI2SRDY; RCC_CFGR
 * I2SSRC = 0 selects PLLI2S (and not the external I2S_CKIN). */
void chip_i2s_pll_start(void)
{
#define I2S_PLL_REG ((CFG_I2S_PLL_N << RCC_PLLI2SCFGR_PLLI2SN_Pos) | (CFG_I2S_PLL_R << RCC_PLLI2SCFGR_PLLI2SR_Pos))
    if ((RCC->CR & RCC_CR_PLLI2SRDY) && RCC->PLLI2SCFGR == I2S_PLL_REG) {
        return; /* already running as asked */
    }
#if !CLK_USE_PLL
    RCC->PLLCFGR = (RCC->PLLCFGR & ~(RCC_PLLCFGR_PLLM | RCC_PLLCFGR_PLLSRC)) |
                   (CFG_PLL_M << RCC_PLLCFGR_PLLM_Pos) |
                   (CFG_CLK_SRC == CLK_SRC_HSE ? RCC_PLLCFGR_PLLSRC_HSE : RCC_PLLCFGR_PLLSRC_HSI);
#endif
    RCC->CR &= ~RCC_CR_PLLI2SON;
    WAIT(!(RCC->CR & RCC_CR_PLLI2SRDY));
    RCC->PLLI2SCFGR = I2S_PLL_REG;
    RCC->CFGR &= ~RCC_CFGR_I2SSRC;
    RCC->CR |= RCC_CR_PLLI2SON;
    WAIT(RCC->CR & RCC_CR_PLLI2SRDY);
}
