/* timer_start() (drivers/tim.c). */
#include "sim.h"
#include "timer.h"

static void on_tick(void)
{
}

int main(void)
{
    timer_start(TIM_TIM3, 1000u, 1u, on_tick);
    /* URS: the UG that loads the prescaler must not raise an interrupt, or the
     * handler runs once straight away. */
    CHECK(TIM3->CR1 & TIM_CR1_URS);
    CHECK(TIM3->CR1 & TIM_CR1_CEN);
    CHECK(TIM3->EGR == TIM_EGR_UG);
    CHECK(TIM3->DIER == TIM_DIER_UIE);
    CHECK(TIM3->ARR == TIM_ARR(TIM_TIM3_CLK_HZ, 1000u));
    CHECK(TIM3->PSC == TIM_PSC(TIM_TIM3_CLK_HZ, 1000u));

    timer_stop(TIM3);
    CHECK(!(TIM3->CR1 & TIM_CR1_CEN));
    CHECK(!(TIM3->DIER & TIM_DIER_UIE));
    return 0;
}
