/* timer.h - periodic interrupts and PWM outputs on TIMx.
 *
 *   timer_start(TIM_TIM3, 1000u, 2u);     // 1 kHz interrupt, priority 2
 *   void TIM_TIM3_ISR(void) { timer_ack(TIM3); ... }
 *
 * or name your own handler, and the driver acknowledges the interrupt for you:
 *
 *   static void control_loop(void) { ... }
 *   timer_start(TIM_TIM3, 1000u, 2u, control_loop);
 *
 * Use one or the other on a given timer: if TIM_TIM3_ISR is defined, it owns
 * the vector and a handler passed to timer_start() is never called.
 *
 *   pwm_init(TIM_TIM3, 1u, 20000u);       // channel 1, 20 kHz
 *   pwm_set(TIM3, 1u, 250u);              // 25.0 %
 *
 * PWM pins go in BOARD_PINS with the timer's AF number. One timer has one
 * frequency: pwm_init() on a second channel must repeat it. Frequencies must
 * be constants (the dividers are computed by the compiler). */
#ifndef FW_TIMER_H
#define FW_TIMER_H

#include "fw.h"
#include "tz_periph.h"

#define TIM_TICKS(clk, hz) ((clk) / (hz))
#define TIM_PSC(clk, hz)   ((TIM_TICKS(clk, hz) - 1u) / 65536u)
#define TIM_ARR(clk, hz)   (TIM_TICKS(clk, hz) / (TIM_PSC(clk, hz) + 1u) - 1u)

#define TIM_CHECK(clk, hz)                                                        \
    FW_STATIC_ASSERT((hz) > 0u && TIM_TICKS(clk, hz) >= 2u,                       \
                     "frequency too high for this timer clock")

/* timer_start(inst, hz, priority[, handler]) */
#define timer_start(inst, hz, ...) \
    FW_PICK2(__VA_ARGS__, FW_TIMER_START_FN, FW_TIMER_START, )(inst, hz, __VA_ARGS__)

#define FW_TIMER_START(inst, hz, priority) FW_TIMER_START_FN(inst, hz, priority, NULL)

#define FW_TIMER_START_FN(inst, hz, priority, handler)                            \
    do {                                                                          \
        TIM_CHECK(FW_XCAT(inst, _CLK_HZ), hz);                                    \
        FW_CHECK_NS_IRQ(FW_XCAT(inst, _IRQN));                                    \
        FW_CHECK_NS_PERIPH(inst);                                                \
        FW_XCAT(inst, _CLK_ENABLE)();                                             \
        timer_set_handler(FW_XCAT(inst, _REG), (handler));                        \
        timer_setup(FW_XCAT(inst, _REG), TIM_PSC(FW_XCAT(inst, _CLK_HZ), hz),     \
                    TIM_ARR(FW_XCAT(inst, _CLK_HZ), hz));                         \
        NVIC_SetPriority(FW_XCAT(inst, _IRQN), (priority));                       \
        NVIC_EnableIRQ(FW_XCAT(inst, _IRQN));                                     \
    } while (0)

/* timer_trigger_start(inst, hz): no interrupt; TRGO pulses at `hz` (update
 * event), for a DAC or ADC trigger source. Stop it with timer_stop(). */
#define timer_trigger_start(inst, hz)                                             \
    do {                                                                          \
        TIM_CHECK(FW_XCAT(inst, _CLK_HZ), hz);                                    \
        FW_CHECK_NS_PERIPH(inst);                                                \
        FW_XCAT(inst, _CLK_ENABLE)();                                             \
        timer_trigger_setup(FW_XCAT(inst, _REG), TIM_PSC(FW_XCAT(inst, _CLK_HZ), hz), \
                            TIM_ARR(FW_XCAT(inst, _CLK_HZ), hz));                 \
    } while (0)

/* channel: 1..4 (check the datasheet for how many the timer really has). */
#define pwm_init(inst, channel, hz)                                               \
    do {                                                                          \
        TIM_CHECK(FW_XCAT(inst, _CLK_HZ), hz);                                    \
        FW_STATIC_ASSERT((channel) >= 1 && (channel) <= 4, "PWM channel is 1..4"); \
        FW_CHECK_NS_PERIPH(inst);                                                \
        FW_XCAT(inst, _CLK_ENABLE)();                                             \
        pwm_setup(FW_XCAT(inst, _REG), (channel), TIM_PSC(FW_XCAT(inst, _CLK_HZ), hz), \
                  TIM_ARR(FW_XCAT(inst, _CLK_HZ), hz));                           \
    } while (0)

void timer_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr);
void timer_trigger_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr); /* timer_trigger_start() */
void timer_stop(TIM_TypeDef *t);
/* What the driver's handler for `t` calls; timer_start() sets it. */
void timer_set_handler(TIM_TypeDef *t, void (*handler)(void));
void pwm_setup(TIM_TypeDef *t, unsigned channel, uint32_t psc, uint32_t arr);
/* duty in 1/1000 of the period, 0..1000; starts at 0. */
void pwm_set(TIM_TypeDef *t, unsigned channel, uint32_t permille);

/* Clear the update flag; first thing in the handler. */
static inline void timer_ack(TIM_TypeDef *t)
{
    t->SR = ~(uint32_t)TIM_SR_UIF;
}

#endif
