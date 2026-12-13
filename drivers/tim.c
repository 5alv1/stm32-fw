/* tim.c - update interrupt and PWM on the general-purpose/advanced timers,
 * whose basic registers are the same on every STM32 family. */
#include "timer.h"

void timer_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr)
{
    t->CR1 = 0;
    t->PSC = psc;
    t->ARR = arr;
    t->EGR = TIM_EGR_UG; /* load PSC now ... */
    t->SR = 0;           /* ... without leaving an interrupt pending */
    t->DIER = TIM_DIER_UIE;
    t->CR1 = TIM_CR1_CEN;
}

void timer_stop(TIM_TypeDef *t)
{
    t->CR1 &= ~TIM_CR1_CEN;
    t->DIER &= ~TIM_DIER_UIE;
}

static volatile uint32_t *ccr_of(TIM_TypeDef *t, unsigned channel)
{
    switch (channel) {
    case 1u:
        return &t->CCR1;
    case 2u:
        return &t->CCR2;
    case 3u:
        return &t->CCR3;
    default:
        return &t->CCR4;
    }
}

void pwm_setup(TIM_TypeDef *t, unsigned channel, uint32_t psc, uint32_t arr)
{
    volatile uint32_t *ccmr = channel <= 2u ? &t->CCMR1 : &t->CCMR2;
    unsigned shift = ((channel - 1u) & 1u) * 8u; /* odd channels low byte */

    t->PSC = psc;
    t->ARR = arr;
    *ccr_of(t, channel) = 0;
    /* OCxM = 0b110 (PWM mode 1), compare value preloaded. */
    *ccmr = (*ccmr & ~((TIM_CCMR1_OC1M | TIM_CCMR1_CC1S) << shift)) |
            (((6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE) << shift);
    t->CCER |= TIM_CCER_CC1E << ((channel - 1u) * 4u);
    if (IS_TIM_BREAK_INSTANCE(t)) {
        t->BDTR |= TIM_BDTR_MOE; /* outputs stay off without it */
    }
    t->CR1 |= TIM_CR1_ARPE;
    t->EGR = TIM_EGR_UG;
    t->CR1 |= TIM_CR1_CEN;
}

void pwm_set(TIM_TypeDef *t, unsigned channel, uint32_t permille)
{
    if (permille > 1000u) {
        permille = 1000u;
    }
    *ccr_of(t, channel) = (t->ARR + 1u) * permille / 1000u;
}
