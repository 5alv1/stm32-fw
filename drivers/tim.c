/* tim.c - update interrupt and PWM on the general-purpose/advanced timers,
 * whose basic registers are the same on every STM32 family. */
#include "timer.h"

void timer_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr)
{
    /* URS: only an overflow sets UIF, not the UG below. Clearing UIF after UG
     * is not enough, the hardware can set it after the clear. */
    t->CR1 = TIM_CR1_URS;
    t->PSC = psc;
    t->ARR = arr;
    t->EGR = TIM_EGR_UG; /* load PSC now */
    t->SR = 0;           /* drop an update left from before */
    t->DIER = TIM_DIER_UIE;
    t->CR1 = TIM_CR1_URS | TIM_CR1_CEN;
}

/* CR2.MMS = 0b010: TRGO is the update event (RM0438 TIMx_CR2; ST: LL_TIM_TRGO_UPDATE). */
#define MMS_UPDATE 2u

void timer_trigger_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr)
{
    t->CR1 = TIM_CR1_URS;
    t->CR2 &= ~TIM_CR2_MMS; /* the UG below must not pulse TRGO */
    t->PSC = psc;
    t->ARR = arr;
    t->EGR = TIM_EGR_UG; /* load PSC now */
    t->SR = 0;
    t->DIER = 0;
    t->CR2 |= MMS_UPDATE << TIM_CR2_MMS_Pos;
    t->CR1 = TIM_CR1_URS | TIM_CR1_CEN;
}

void timer_stop(TIM_TypeDef *t)
{
    t->CR1 &= ~TIM_CR1_CEN;
    t->DIER &= ~TIM_DIER_UIE;
}

/* One slot per timer chip.h lists (TIM_VECTORS). */
#define TIM_SLOT(stem) SLOT_##stem,
enum { TIM_VECTORS(TIM_SLOT) SLOT_COUNT };

static void (*volatile handlers[SLOT_COUNT])(void);

void timer_set_handler(TIM_TypeDef *t, void (*handler)(void))
{
#define TIM_SET(stem)                  \
    if (t == stem##_REG) {             \
        handlers[SLOT_##stem] = handler; \
    }
    TIM_VECTORS(TIM_SET)
}

void Default_Handler(void); /* generated vectors.c */

static void timer_dispatch(TIM_TypeDef *t, unsigned slot)
{
    if (!(t->DIER & TIM_DIER_UIE)) {
        return; /* timer_stop() while the interrupt was already pending */
    }
    void (*fn)(void) = handlers[slot];
    if (!fn) {
        Default_Handler(); /* enabled, but nobody handles it */
    }
    timer_ack(t);
    fn();
}

/* Weak, so an application's own TIM_TIMx_ISR replaces it. These also beat the
 * weak aliases in vectors.c because the linker takes the first weak definition
 * and vectors.o is linked last. */
#define TIM_HANDLER(stem)                          \
    void stem##_ISR(void);                         \
    __attribute__((weak)) void stem##_ISR(void)    \
    {                                              \
        timer_dispatch(stem##_REG, SLOT_##stem);   \
    }
TIM_VECTORS(TIM_HANDLER)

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

/* OCxM = 0b101: the output reference is forced high, whatever CNT and CCR say. */
#define OCM_FORCED_ACTIVE 5u
#define OCM_PWM1 6u

static void pwm_mode(TIM_TypeDef *t, unsigned channel, uint32_t mode)
{
    volatile uint32_t *ccmr = channel <= 2u ? &t->CCMR1 : &t->CCMR2;
    unsigned shift = ((channel - 1u) & 1u) * 8u;
    uint32_t v = (*ccmr & ~(TIM_CCMR1_OC1M << shift)) | (mode << TIM_CCMR1_OC1M_Pos << shift);
    if (v != *ccmr) {
        *ccmr = v;
    }
}

void pwm_set(TIM_TypeDef *t, unsigned channel, uint32_t permille)
{
    uint32_t arr = t->ARR;
    if (permille >= 1000u) {
        /* In PWM mode 1 a CCR above ARR is 100 %, but ARR + 1 does not fit a
         * 16-bit CCR when ARR = 0xFFFF (it would become 0 = 0 %), nor a 32-bit
         * one at 0xFFFFFFFF. There the output is forced high instead; CCR keeps
         * its last value, which is what the output follows (until the next
         * update) when a lower duty puts the mode back. */
        if (arr == 0xFFFFu || arr == 0xFFFFFFFFu) {
            pwm_mode(t, channel, OCM_FORCED_ACTIVE);
            return;
        }
        pwm_mode(t, channel, OCM_PWM1);
        *ccr_of(t, channel) = arr + 1u;
        return;
    }
    pwm_mode(t, channel, OCM_PWM1);
    /* floor((arr + 1) * permille / 1000) without a 64-bit product or division
     * (the Cortex-M0 has neither), and without arr + 1 wrapping at 0xFFFFFFFF:
     * split arr + 1 = whole * 1000 + rest. whole * permille cannot overflow,
     * as whole <= 4294967 and permille <= 999. */
    uint32_t whole = arr / 1000u;
    uint32_t rest = arr % 1000u + 1u; /* 1 .. 1000 */
    *ccr_of(t, channel) = whole * permille + rest * permille / 1000u;
}
