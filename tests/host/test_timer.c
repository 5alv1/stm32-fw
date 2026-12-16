/* timer_start() (drivers/tim.c). */
#include "sim.h"
#include "timer.h"

static unsigned ticks;

static void on_tick(void)
{
    ticks++;
}

void TIM_TIM3_ISR(void);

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

    TIM_TIM3_ISR();
    CHECK(ticks == 1u);

    timer_stop(TIM3);
    CHECK(!(TIM3->CR1 & TIM_CR1_CEN));
    CHECK(!(TIM3->DIER & TIM_DIER_UIE));
    /* The interrupt was already pending when the timer was stopped. */
    TIM_TIM3_ISR();
    CHECK(ticks == 1u);

    /* PWM: 100 % must never be a 0 % that was truncated away. */
    pwm_init(TIM_TIM3, 1u, 20000u);
#define OC1M_OF(r) (((r) & TIM_CCMR1_OC1M) >> TIM_CCMR1_OC1M_Pos)
    CHECK(OC1M_OF(TIM3->CCMR1) == 6u);
    HW(TIM3->ARR) = 999u;
    pwm_set(TIM3, 1u, 250u);
    CHECK(TIM3->CCR1 == 250u);
    pwm_set(TIM3, 1u, 1000u);
    CHECK(TIM3->CCR1 == 1000u); /* above ARR: always high in PWM mode 1 */
    CHECK(OC1M_OF(TIM3->CCMR1) == 6u);
    pwm_set(TIM3, 1u, 5000u);
    CHECK(TIM3->CCR1 == 1000u);
    pwm_set(TIM3, 1u, 0u);
    CHECK(TIM3->CCR1 == 0u);

    /* ARR = 0xFFFF: ARR + 1 does not fit a 16-bit CCR, force the output high. */
    HW(TIM3->ARR) = 0xFFFFu;
    pwm_set(TIM3, 1u, 500u);
    CHECK(TIM3->CCR1 == 32768u);
    pwm_set(TIM3, 1u, 1000u);
    CHECK(OC1M_OF(TIM3->CCMR1) == 5u);
    CHECK(TIM3->CCR1 == 32768u); /* nothing written that could truncate to 0 */
    CHECK(TIM3->CCMR1 & TIM_CCMR1_OC1PE);
    pwm_set(TIM3, 1u, 250u);
    CHECK(OC1M_OF(TIM3->CCMR1) == 6u);
    CHECK(TIM3->CCR1 == 16384u);
    CHECK(TIM3->CCMR1 & TIM_CCMR1_OC1PE);

    /* A 32-bit timer: (ARR + 1) * permille does not fit 32 bits, and ARR + 1
     * wraps at 0xFFFFFFFF. Compare with the 64-bit product. */
    static const uint32_t arrs[] = {0u, 999u, 1000u, 4294966u, 4294967u, 4294999u, 0x7FFFFFFFu,
                                    0xFFFFFFFEu, 0xFFFFFFFFu};
    for (unsigned i = 0; i < sizeof arrs / sizeof arrs[0]; i++) {
        for (uint32_t pm = 0; pm < 1000u; pm += (pm < 3u || pm > 996u) ? 1u : 71u) {
            HW(TIM3->ARR) = arrs[i];
            pwm_set(TIM3, 1u, pm);
            CHECK(OC1M_OF(TIM3->CCMR1) == 6u);
            CHECK(TIM3->CCR1 == (uint32_t)(((uint64_t)arrs[i] + 1u) * pm / 1000u));
        }
    }
    return 0;
}
