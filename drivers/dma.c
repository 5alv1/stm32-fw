/* dma.c - waiting, events and interrupts; the registers are in dma_v*.c. */
#include "dma_ll.h"

/* Controller 1 or 2, channels or streams 0..8. */
#define SLOTS    18u
#define SLOT(r)  ((DMA_ROUTE_CTRL(r) - 1u) * 9u + DMA_ROUTE_CH(r))

static volatile uint32_t seen[SLOTS];
static volatile dma_fn handlers[SLOTS];
/* Events dma_events() took off a channel that has a handler: the flags are
 * cleared by then, so dispatch() hands them over from here. */
static volatile uint32_t owed[SLOTS];
/* Counts the transfers started: a DONE handler may start the next one before
 * dma_wait() gets to end the finished one. */
static volatile uint32_t started[SLOTS];
/* The events the previous transfer had seen when the current one started. */
static volatile uint32_t ended[SLOTS];
static struct {
    volatile uint32_t *reg;
    uint32_t mask;
} owners[SLOTS];

void dma_request_owner(uint32_t route, volatile uint32_t *reg, uint32_t mask)
{
    owners[SLOT(route)].reg = reg;
    owners[SLOT(route)].mask = mask;
}

bool dma_request_owned(uint32_t route, const volatile uint32_t *reg)
{
    return owners[SLOT(route)].reg == reg;
}

static void release(uint32_t route)
{
    volatile uint32_t *reg = owners[SLOT(route)].reg;
    if (reg) {
        *reg &= ~owners[SLOT(route)].mask;
        owners[SLOT(route)].reg = NULL;
    }
}

static size_t item_size(uint32_t flags)
{
    return (flags & DMA_32BIT) ? 4u : (flags & DMA_16BIT) ? 2u : 1u;
}

enum fw_status dma_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                         uint32_t flags)
{
    if (count == 0u || count > 0xFFFFu / item_size(flags)) {
        return FW_ERR_RANGE;
    }
    enum fw_status st = dma_ll_stop(route);
    if (st != FW_OK) {
        return st;
    }
    release(route);
    /* Flags first, then the memory of them: an event the channel raised just
     * before it stopped (or whose interrupt is still pending) must not turn up
     * as DONE of the transfer that starts now. With interrupts masked no handler
     * can run between the two; a handler that runs later finds no flag. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    dma_ll_clear(route);
    ended[SLOT(route)] = seen[SLOT(route)];
    seen[SLOT(route)] = 0;
    owed[SLOT(route)] = 0;
    started[SLOT(route)]++;
    __set_PRIMASK(primask);
    __DMB(); /* what the CPU wrote to the buffer is in memory */
    return dma_ll_start(route, periph, mem, count, flags, handlers[SLOT(route)] != NULL);
}

uint32_t dma_events(uint32_t route)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    uint32_t taken = dma_ll_take_events(route);
    seen[SLOT(route)] |= taken;
    if (taken && handlers[SLOT(route)]) {
        owed[SLOT(route)] |= taken;
        NVIC_SetPendingIRQ(dma_ll_irqn(route)); /* its own request may be gone with the flags */
    }
    uint32_t events = seen[SLOT(route)];
    __set_PRIMASK(primask);
    return events;
}

size_t dma_remaining(uint32_t route)
{
    return dma_ll_remaining(route);
}

enum fw_status dma_wait(uint32_t route)
{
    /* A handler may start the next transfer at any point from here on. */
    uint32_t transfer = started[SLOT(route)];
    uint32_t start = millis();
    uint32_t left = dma_ll_progress(route);
    for (;;) {
        uint32_t events = dma_events(route);
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        bool same = started[SLOT(route)] == transfer;
        uint32_t before = ended[SLOT(route)];
        if (same && (events & (DMA_EV_DONE | DMA_EV_ERROR)) == DMA_EV_DONE) {
            release(route);
        }
        __set_PRIMASK(primask);
        if (!same) {
            /* The one waited for is over, and the channel is not ours to end. */
            __DMB();
            return (before & (DMA_EV_DONE | DMA_EV_ERROR)) == DMA_EV_DONE ? FW_OK : FW_ERR_BUS;
        }
        if (events & DMA_EV_ERROR) {
            dma_stop(route);
            return FW_ERR_BUS;
        }
        if (events & DMA_EV_DONE) {
            __DMB(); /* before the CPU reads what arrived */
            return FW_OK;
        }
        uint32_t now = dma_ll_progress(route);
        if (now != left) {
            left = now;
            start = millis();
        } else if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            dma_stop(route);
            return FW_ERR_TIMEOUT;
        }
    }
}

void dma_stop(uint32_t route)
{
    (void)dma_ll_stop(route); /* a channel that does not stop is reported by the next dma_start() */
    release(route);
}

void (dma_on_event)(uint32_t route, uint32_t priority, dma_fn handler)
{
    if (!handler) {
        /* Without this a running transfer keeps interrupting, with nobody to
         * clear its flags. The NVIC line may serve other channels: it stays. */
        dma_ll_irq_off(route);
        owed[SLOT(route)] = 0;
    }
    handlers[SLOT(route)] = handler;
    if (handler) {
        NVIC_SetPriority(dma_ll_irqn(route), priority);
        NVIC_EnableIRQ(dma_ll_irqn(route));
    }
}

/* One interrupt may serve several channels: only those with a handler are
 * looked at, so polled ones keep their flags. */
static void dispatch(unsigned ctrl, unsigned first, unsigned last)
{
    for (unsigned ch = first; ch <= last; ch++) {
        uint32_t route = DMA_ROUTE(ctrl, ch, 0u);
        dma_fn fn = handlers[SLOT(route)];
        if (!fn) {
            continue;
        }
        uint32_t primask = __get_PRIMASK(); /* against dma_events() in a higher handler */
        __disable_irq();
        uint32_t events = dma_ll_take_events(route) | owed[SLOT(route)];
        owed[SLOT(route)] = 0;
        seen[SLOT(route)] |= events;
        __set_PRIMASK(primask);
        if (events) {
            fn(events);
        }
    }
}

/* Weak, so an application's own handler replaces it; see tim.c. */
#define DMA_HANDLER(name, ctrl, first, last)   \
    void name(void);                           \
    __attribute__((weak)) void name(void)      \
    {                                          \
        dispatch(ctrl, first, last);           \
    }
DMA_VECTORS(DMA_HANDLER)
