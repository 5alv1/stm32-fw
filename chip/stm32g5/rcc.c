/* chip/stm32g5/rcc.c - HSI at 64 MHz (see chip.h for status). */
#include "clock.h"

void clock_init(void)
{
    /* Undo any HSI divider a bootloader may have left, keep reset wait states. */
    RCC->CR &= ~RCC_CR_HSIDIV;
    while (!(RCC->CR & RCC_CR_HSIDIVF)) {
    }
    RCC->CCIPR1 &= ~RCC_CCIPR1_LPUART1SEL; /* LPUART1 kernel clock = PCLK3 */
    SystemCoreClock = HCLK_HZ;
}
