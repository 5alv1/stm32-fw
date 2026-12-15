/* exti_v1.c - EXTI with the pin-to-line mux in SYSCFG (F0, F1-style, F4). */
#include "gpio_irq.h"

__attribute__((weak)) void gpio_irq_handler(unsigned line)
{
    (void)line;
}

static volatile gpio_irq_fn handlers[16];

/* Parentheses: don't expand the macros from gpio_irq.h. */
void (gpio_irq_enable)(pin_t p, enum gpio_edge edge, uint32_t priority)
{
    (gpio_irq_attach)(p, edge, priority, NULL);
}

void (gpio_irq_attach)(pin_t p, enum gpio_edge edge, uint32_t priority, gpio_irq_fn handler)
{
    unsigned line = p & 15u;
    unsigned shift = (line & 3u) * 4u;
    uint32_t bit = 1u << line;

    /* Re-attaching a line that is live: mask it while the mux and the edges
     * change, so the edge the change itself can make never reaches the new
     * handler (the pending flag is cleared below, before it is unmasked). */
    EXTI->IMR &= ~bit;
    handlers[line] = handler; /* before the line is unmasked */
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
        /* A masked line can be pending too: a neighbour on the same vector
         * must not run its handler. */
        uint32_t bit = 1u << line;
        if ((EXTI->IMR & bit) && (EXTI->PR & bit)) {
            EXTI->PR = bit;
            gpio_irq_fn fn = handlers[line];
            if (fn) {
                fn(line);
            } else {
                gpio_irq_handler(line);
            }
        }
    }
}

#define EXTI_HANDLER(name, first, last) \
    void name(void);                    \
    void name(void) { exti_dispatch(first, last); }
EXTI_VECTORS(EXTI_HANDLER)
