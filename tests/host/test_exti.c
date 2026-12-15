/* Pin interrupts (drivers/exti_v*.c): which handler runs for which line. */
#include "gpio_irq.h"
#include "sim.h"

static unsigned calls[16];

static void on_line(unsigned line)
{
    calls[line]++;
}

static unsigned calls2;

static void on_line2(unsigned line)
{
    (void)line;
    calls2++;
}

#define DECLARE(name, first, last) void name(void);
EXTI_VECTORS(DECLARE)

/* The vector that serves `line`, as the NVIC would call it. */
static void interrupt(unsigned line)
{
#define RUN(name, first, last)           \
    if (line - (first) <= (last) - (first)) { \
        name();                          \
    }
    EXTI_VECTORS(RUN)
}

/* The hardware latches rising edges on the lines of `bits`, masked or not. */
static void edges(uint32_t bits)
{
#ifdef EXTI_RTSR1_RT0
    HW(EXTI->RPR1) = bits;
    HW(EXTI->FPR1) = 0;
#else
    HW(EXTI->PR) = bits;
#endif
}

int main(void)
{
    /* Lines 5 and 6 share a vector on F0, F4 and G0. */
    gpio_irq_enable(PIN(A, 5), GPIO_EDGE_RISING, 1u, on_line);
    gpio_irq_enable(PIN(B, 6), GPIO_EDGE_RISING, 1u, on_line);

    edges(1u << 5);
    interrupt(5u);
    CHECK(calls[5] == 1u && calls[6] == 0u);
    edges(1u << 6);
    interrupt(6u);
    CHECK(calls[5] == 1u && calls[6] == 1u);

    /* An edge on a disabled line must not run its handler when its neighbour's
     * interrupt finds it pending. */
    gpio_irq_disable(PIN(A, 5));
    edges((1u << 5) | (1u << 6));
    interrupt(6u);
    CHECK(calls[5] == 1u && calls[6] == 2u);
    edges(1u << 5);
    interrupt(5u);
    CHECK(calls[5] == 1u);

    /* Enabled again, it works again. */
    gpio_irq_enable(PIN(A, 5), GPIO_EDGE_RISING, 1u, on_line);
    edges(1u << 5);
    interrupt(5u);
    CHECK(calls[5] == 2u);

    /* Re-attached while live: unmasked again, with the new handler and mux. */
    gpio_irq_enable(PIN(B, 5), GPIO_EDGE_RISING, 1u, on_line2);
    edges(0u); /* (memory does not clear a flag written with 1) */
    interrupt(5u);
    CHECK(calls[5] == 2u && calls2 == 0u);
#ifdef EXTI_RTSR1_RT0
    CHECK(EXTI->IMR1 & (1u << 5));
    CHECK(((EXTI->EXTICR[1] >> 8) & 0xFFu) == 1u); /* port B */
#else
    CHECK(EXTI->IMR & (1u << 5));
    CHECK(((SYSCFG->EXTICR[1] >> 4) & 0xFu) == 1u);
#endif
    edges(1u << 5);
    interrupt(5u);
    CHECK(calls[5] == 2u && calls2 == 1u);
    return 0;
}
