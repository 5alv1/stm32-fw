/* gpio_irq.h - interrupts on pin edges (EXTI).
 *
 * One EXTI line per pin number: PA5 and PC5 share line 5, so only one of them
 * can be an interrupt source at a time. Configure the pin first (BOARD_PINS),
 * then enable it here, naming the function to call if you like:
 *
 *   static void on_button(unsigned line) { ... }
 *   gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 2u, on_button);
 *
 * Without a fourth argument the pin's interrupts go to gpio_irq_handler().
 * The driver clears the pending flag before calling either.
 *
 * TrustZone: the non-secure image needs the line's EXTIn_IRQn in CFG_TZ_NS_IRQS
 * (tz_irq.h); with a constant pin the build checks it. */
#ifndef FW_GPIO_IRQ_H
#define FW_GPIO_IRQ_H

#include "gpio.h"

enum gpio_edge { GPIO_EDGE_RISING = 1, GPIO_EDGE_FALLING = 2, GPIO_EDGE_BOTH = 3 };

typedef void (*gpio_irq_fn)(unsigned line);

void gpio_irq_enable(pin_t p, enum gpio_edge edge, uint32_t priority);
/* Same, calling `handler` for this pin's line (NULL: gpio_irq_handler). */
void gpio_irq_attach(pin_t p, enum gpio_edge edge, uint32_t priority, gpio_irq_fn handler);
void gpio_irq_disable(pin_t p);

#define gpio_irq_attach(p, edge, priority, handler)                     \
    do {                                                                \
        FW_CHECK_NS_IRQ_IF(__builtin_constant_p(p), EXTI_LINE_IRQN((p) & 15u));         \
        (gpio_irq_attach)((p), (edge), (priority), (handler));          \
    } while (0)

/* gpio_irq_enable(pin, edge, priority[, handler]) */
#define gpio_irq_enable(p, edge, ...)                                  \
    FW_PICK2(__VA_ARGS__, FW_GPIO_IRQ_FN, FW_GPIO_IRQ, )(p, edge, __VA_ARGS__)
#define FW_GPIO_IRQ_FN(p, edge, priority, handler) gpio_irq_attach(p, edge, priority, handler)
#define FW_GPIO_IRQ(p, edge, priority)                                  \
    do {                                                                \
        FW_CHECK_NS_IRQ_IF(__builtin_constant_p(p), EXTI_LINE_IRQN((p) & 15u));         \
        (gpio_irq_enable)((p), (edge), (priority));                     \
    } while (0)

/* Called from the EXTI interrupt once per pending line (0..15) that has no
 * handler of its own. The default does nothing; define yours to replace it. */
void gpio_irq_handler(unsigned line);

#endif
