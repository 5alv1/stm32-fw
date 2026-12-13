#include "fw.h"

/* PG2..PG15 are supplied by VDDIO2: without IOSV they stay dead. */
void board_early_init(void)
{
    RCC->APB1ENR1 |= RCC_APB1ENR1_PWREN;
    (void)RCC->APB1ENR1;
    PWR->CR2 |= PWR_CR2_IOSV;
}
