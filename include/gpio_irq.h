/* gpio_irq.h - interrupts on pin edges (EXTI).
 *
 * One EXTI line per pin number: PA5 and PC5 share line 5, so only one of them
 * can be an interrupt source at a time. Configure the pin first (BOARD_PINS),
 * then enable it here, and define gpio_irq_handler().
 *
 * TrustZone: list the line's EXTIn_IRQn in BOARD_TZ_NS_IRQS if the non-secure
 * image handles it. */
#ifndef FW_GPIO_IRQ_H
#define FW_GPIO_IRQ_H

#include "gpio.h"

enum gpio_edge { GPIO_EDGE_RISING = 1, GPIO_EDGE_FALLING = 2, GPIO_EDGE_BOTH = 3 };

void gpio_irq_enable(pin_t p, enum gpio_edge edge, uint32_t priority);
void gpio_irq_disable(pin_t p);

/* Called from the EXTI interrupt once per pending line (0..15). The default
 * does nothing; define your own to replace it. */
void gpio_irq_handler(unsigned line);

#endif
