/* chip/stm32g5/rcc.c - program the values chip.h derived.
 * With TrustZone this runs in the secure image only; the non-secure image
 * uses the same compile-time frequencies without touching RCC. */
#include "clock.h"

#define WAIT(cond)    \
    while (!(cond)) { \
    }

/* RCC_CFGR1 SYSSW/SYSSWS, RCC_PLL1CFGR PLL1SRC and PWR_VOSCR VOS encodings. */
#define SW_HSI     0u
#define SW_HSE     1u
#define SW_PLL1    2u
#define PLLSRC_HSI 1u
#define PLLSRC_HSE 2u
#define VOS_SCALE0 3u
#define VOS_SCALE1 2u

/* PLL1RGE: 1-2, 2-4, 4-8, 8-16 MHz. */
#define PLL_RGE (CLK_PLL_REF_HZ >= 8000000u ? 3u : CLK_PLL_REF_HZ >= 4000000u ? 2u \
                 : CLK_PLL_REF_HZ >= 2000000u ? 1u : 0u)

#if CLK_USE_PLL
static void flash_timing(uint32_t ws)
{
    FLASH->ACR = (FLASH->ACR & ~(FLASH_ACR_LATENCY | FLASH_ACR_WRHIGHFREQ)) |
                 (ws << FLASH_ACR_LATENCY_Pos) | (CLK_FLASH_DELAY << FLASH_ACR_WRHIGHFREQ_Pos);
    WAIT((FLASH->ACR & FLASH_ACR_LATENCY) == (ws << FLASH_ACR_LATENCY_Pos));
}
#endif

static void sysclk_select(uint32_t sw)
{
    RCC->CFGR1 = (RCC->CFGR1 & ~RCC_CFGR1_SYSSW) | (sw << RCC_CFGR1_SYSSW_Pos);
    WAIT(((RCC->CFGR1 & RCC_CFGR1_SYSSWS) >> RCC_CFGR1_SYSSWS_Pos) == sw);
}

#if CLK_USE_PLL
/* clock_init() also runs after a Stop that was never entered (an interrupt was
 * already pending), with PLL1 still driving the system. A PLL in use cannot be
 * switched off or reprogrammed, so move to HSI first. */
static void leave_pll(void)
{
    if (((RCC->CFGR1 & RCC_CFGR1_SYSSWS) >> RCC_CFGR1_SYSSWS_Pos) != SW_PLL1) {
        return;
    }
    chip_flash_for_hsi(); /* HSI is faster than a slow PLL setting */
    RCC->CR |= RCC_CR_HSION;
    WAIT(RCC->CR & RCC_CR_HSIRDY);
    sysclk_select(SW_HSI);
}
#endif

void clock_init(void)
{
#if CLK_USE_PLL
    leave_pll();
#endif

    /* Undo any HSI divider a bootloader may have left, keep reset wait states. */
    RCC->CR &= ~RCC_CR_HSIDIV;
    WAIT(RCC->CR & RCC_CR_HSIDIVF);

#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_BYPASS
    /* HSEBYP can be written only while HSE is off: its own write, first. */
    RCC->CR |= RCC_CR_HSEBYP;
#endif
    RCC->CR |= RCC_CR_HSEON;
    WAIT(RCC->CR & RCC_CR_HSERDY);
#endif

#if CLK_USE_PLL
    /* Voltage first, then wait states that suit both the old and new clock
     * (64 MHz needs one in either range), then switch. */
    PWR->VOSCR = (PWR->VOSCR & ~PWR_VOSCR_VOS) |
                 ((CLK_VOS_RANGE == 0u ? VOS_SCALE0 : VOS_SCALE1) << PWR_VOSCR_VOS_Pos);
    WAIT((PWR->VOSSR & (PWR_VOSSR_VOSRDY | PWR_VOSSR_ACTVOSRDY)) ==
         (PWR_VOSSR_VOSRDY | PWR_VOSSR_ACTVOSRDY));
    flash_timing(CLK_FLASH_WS > 1u ? CLK_FLASH_WS : 1u);
#endif

    /* Bus and ADC dividers before the clock goes up. */
    RCC->CFGR2 = (RCC->CFGR2 & ~(RCC_CFGR2_HPRE | RCC_CFGR2_PPRE1 | RCC_CFGR2_PPRE2 |
                                 RCC_CFGR2_PPRE3)) |
                 (CLK_PPRE_BITS(APB1_DIV) << RCC_CFGR2_PPRE1_Pos) |
                 (CLK_PPRE_BITS(APB2_DIV) << RCC_CFGR2_PPRE2_Pos) |
                 (CLK_PPRE_BITS(APB3_DIV) << RCC_CFGR2_PPRE3_Pos);
    /* ADCDIV codes 0, 1, 2 divide by 1, 2, 4. */
    RCC->CCIPR5 = (RCC->CCIPR5 & ~RCC_CCIPR5_ADCDIV) | ((CLK_ADC_DIV >> 1) << RCC_CCIPR5_ADCDIV_Pos);
    RCC->CCIPR1 &= ~RCC_CCIPR1_LPUART1SEL; /* LPUART1 kernel clock = PCLK3 */

#if CLK_USE_PLL
    RCC->CR &= ~RCC_CR_PLL1ON;
    WAIT(!(RCC->CR & RCC_CR_PLL1RDY));
    RCC->PLL1CFGR = ((CFG_CLK_SRC == CLK_SRC_HSE ? PLLSRC_HSE : PLLSRC_HSI) << RCC_PLL1CFGR_PLL1SRC_Pos) |
                    (PLL_RGE << RCC_PLL1CFGR_PLL1RGE_Pos) |
                    ((CFG_PLL_M) << RCC_PLL1CFGR_PLL1M_Pos) | RCC_PLL1CFGR_PLL1PEN;
    RCC->PLL1DIVR = (RCC->PLL1DIVR & ~(RCC_PLL1DIVR_PLL1N | RCC_PLL1DIVR_PLL1P)) |
                    ((CFG_PLL_N - 1u) << RCC_PLL1DIVR_PLL1N_Pos) |
                    (((CFG_PLL_P) - 1u) << RCC_PLL1DIVR_PLL1P_Pos);
    RCC->CR |= RCC_CR_PLL1ON;
    WAIT(RCC->CR & RCC_CR_PLL1RDY);
    sysclk_select(SW_PLL1);
    flash_timing(CLK_FLASH_WS);
#else
    sysclk_select(CFG_CLK_SRC == CLK_SRC_HSE ? SW_HSE : SW_HSI);
#endif

    SystemCoreClock = HCLK_HZ;
}
