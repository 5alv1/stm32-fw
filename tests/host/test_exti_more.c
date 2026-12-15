/* EXTI pending flags are cleared by writing 1 (drivers/exti_v1.c, exti_v2.c).
 * The write-one-to-clear log (wlog.h) shows what memory cannot: that the driver
 * wrote the line's bit to the pending register(s) before the handler ran, and
 * when the line was attached. */
#include "gpio_irq.h"
#include "sim.h"
#include "wlog.h"

#ifdef EXTI_RTSR1_RT0
#define V2 1
#define PEND_R (&EXTI->RPR1)
#define PEND_F (&EXTI->FPR1)
#else
#define V2 0
#define PEND_R (&EXTI->PR)
#endif

#define DECLARE(name, first, last) void name(void);
EXTI_VECTORS(DECLARE)

static void interrupt(unsigned line)
{
#define RUN(name, first, last)                \
    if (line - (first) <= (last) - (first)) { \
        name();                               \
    }
    EXTI_VECTORS(RUN)
}

static unsigned calls;
static bool cleared_r, cleared_f;
static uint32_t line_bit;

static void on_line(unsigned line)
{
    (void)line;
    calls++;
    cleared_r = false;
    cleared_f = false;
    for (unsigned i = 0; i < wlog_n; i++) {
        if (wlog_buf[i].addr == (uintptr_t)PEND_R && (wlog_buf[i].val & line_bit)) {
            cleared_r = true;
        }
#if V2
        if (wlog_buf[i].addr == (uintptr_t)PEND_F && (wlog_buf[i].val & line_bit)) {
            cleared_f = true;
        }
#endif
    }
}

/* Pending as the hardware latches it: `r` rising, `f` falling (v2 only). */
static void pend(uint32_t r, uint32_t f)
{
#if V2
    HW(EXTI->RPR1) = r;
    HW(EXTI->FPR1) = f;
#else
    (void)f;
    HW(EXTI->PR) = r | f;
#endif
}

int main(void)
{
    const unsigned line = 9u;
    line_bit = 1u << line;
    wlog_watch((const void *)PEND_R);
#if V2
    wlog_watch((const void *)PEND_F);
#endif

    wlog_clear();
    gpio_irq_enable(PIN(A, line), GPIO_EDGE_BOTH, 1u, on_line);
    /* Attaching drops an edge seen before: the line's bit is written 1. */
    CHECK(wlog_count(PEND_R) >= 1u && (wlog_val(PEND_R, 0) & line_bit));
#if V2
    CHECK(wlog_count(PEND_F) >= 1u && (wlog_val(PEND_F, 0) & line_bit));
#endif

    /* A rising edge: both pending registers are written before the handler. */
    pend(line_bit, 0u);
    wlog_clear(); /* the test's own store above is in the log too */
    interrupt(line);
    CHECK(calls == 1u);
    CHECK(cleared_r);
#if V2
    CHECK(cleared_f);
#endif

    /* A falling edge. */
    pend(0u, line_bit);
    wlog_clear();
    interrupt(line);
#if V2
    CHECK(calls == 2u);
    CHECK(cleared_r && cleared_f);
#endif
    return 0;
}
