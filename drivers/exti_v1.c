/* exti_v1.c - EXTI with the pin-to-line mux in SYSCFG (F0, F1-style, F4). */
#include "gpio_irq.h"

__attribute__((weak)) void gpio_irq_handler(unsigned line)
{
    (void)line;
}

void gpio_irq_enable(pin_t p, enum gpio_edge edge, uint32_t priority)
{
    unsigned line = p & 15u;
    unsigned shift = (line & 3u) * 4u;
    uint32_t bit = 1u << line;

    SYSCFG_CLK_ENABLE();
    SYSCFG->EXTICR[line >> 2] =
        (SYSCFG->EXTICR[line >> 2] & ~(0xFu << shift)) | ((uint32_t)(p >> 4) << shift);
    EXTI->RTSR = (edge & GPIO_EDGE_RISING) ? (EXTI->RTSR | bit) : (EXTI->RTSR & ~bit);
    EXTI->FTSR = (edge & GPIO_EDGE_FALLING) ? (EXTI->FTSR | bit) : (EXTI->FTSR & ~bit);
    EXTI->PR = bit; /* drop an edge seen before now */
    EXTI->IMR |= bit;
    NVIC_SetPriority(EXTI_LINE_IRQN(line), priority);
    NVIC_EnableIRQ(EXTI_LINE_IRQN(line));
}

void gpio_irq_disable(pin_t p)
{
    /* The NVIC line stays enabled: other EXTI lines may share it. */
    EXTI->IMR &= ~(1u << (p & 15u));
}

static void exti_dispatch(unsigned first, unsigned last)
{
    for (unsigned line = first; line <= last; line++) {
        if (EXTI->PR & (1u << line)) {
            EXTI->PR = 1u << line;
            gpio_irq_handler(line);
        }
    }
}

#define EXTI_HANDLER(name, first, last) \
    void name(void);                    \
    void name(void) { exti_dispatch(first, last); }
EXTI_VECTORS(EXTI_HANDLER)
