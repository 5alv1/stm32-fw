/* uart.c - UART on any instance (see uart.h). */
#include "uart.h"
#include "dma_ll.h"

#if FW_USART_VERSION == 1
#include "usart_v1.h"
#else
#include "usart_v2.h"
#endif

/* One slot per instance chip.h lists (UART_VECTORS). */
#define UART_SLOT(stem) SLOT_##stem,
enum { UART_VECTORS(UART_SLOT) SLOT_COUNT };

/* Ring buffer: the interrupt writes `head`, the reader writes `tail`, both
 * count up for ever and wrap with the arithmetic. `buf` is NULL while polled. */
struct uart_rx {
    uint8_t *volatile buf;
    uint32_t mask;
    volatile uint32_t head, tail, lost;
    void (*handler)(void);
};

static struct uart_rx ports[SLOT_COUNT];

static struct uart_rx *port_of(USART_TypeDef *u)
{
#define UART_PORT(stem)             \
    if (u == stem##_REG) {          \
        return &ports[SLOT_##stem]; \
    }
    UART_VECTORS(UART_PORT)
    return NULL;
}

void uart_setup(USART_TypeDef *u, uint32_t brr)
{
    struct uart_rx *p = port_of(u);
    usart_ll_init(u, brr, false);
    u->CR3 &= ~USART_CR3_DMAR; /* polled reception: DMA must not take the bytes */
    if (p) {
        p->buf = NULL;
    }
}

void uart_rx_setup(USART_TypeDef *u, uint8_t *buf, size_t size, void (*handler)(void))
{
    struct uart_rx *p = port_of(u);
    if (!p) {
        return;
    }
    usart_ll_rx_irq_enable(u, false);
    (void)usart_ll_rx_irq(u); /* drop a stale byte and overrun */
    p->mask = (uint32_t)size - 1u;
    p->head = p->tail = p->lost = 0;
    p->handler = handler;
    p->buf = buf;
    usart_ll_rx_irq_enable(u, true);
}

void uart_rx_stop(USART_TypeDef *u)
{
    struct uart_rx *p = port_of(u);
    usart_ll_rx_irq_enable(u, false);
    if (p) {
        p->buf = NULL;
    }
}

uint32_t uart_rx_lost(USART_TypeDef *u)
{
    struct uart_rx *p = port_of(u);
    return p ? p->lost : 0u;
}

void Default_Handler(void); /* generated vectors.c */

static void uart_dispatch(USART_TypeDef *u, struct uart_rx *p)
{
    if (!p->buf) {
        /* uart_rx_stop() masked RXNEIE, but an interrupt already pending in the
         * NVIC still arrives. The masked flag cannot raise it again, so leave
         * the byte for a polled reader and return. */
        if (usart_ll_rx_irq_enabled(u)) {
            Default_Handler(); /* enabled, but nobody handles it */
        }
        return;
    }
    if (usart_ll_rx_overrun(u)) {
        p->lost++;
    }
    int c = usart_ll_rx_irq(u);
    if (c < 0) {
        return;
    }
    if (p->head - p->tail <= p->mask) {
        p->buf[p->head & p->mask] = (uint8_t)c;
        __COMPILER_BARRIER(); /* the byte is there before the reader sees it */
        p->head++;
    } else {
        p->lost++;
        return;
    }
    if (p->handler) {
        p->handler();
    }
}

/* Weak, so an application's own UART_<INST>_ISR (and the console's) replaces
 * it; see tim.c for why these beat the aliases in vectors.c. */
#define UART_HANDLER(stem)                                      \
    void stem##_ISR(void);                                      \
    __attribute__((weak)) void stem##_ISR(void)                 \
    {                                                           \
        uart_dispatch(stem##_REG, &ports[SLOT_##stem]);         \
    }
UART_VECTORS(UART_HANDLER)

enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        uint32_t start = millis();
        while (!usart_ll_tx_ready(u)) {
            if (millis() - start >= CFG_IO_TIMEOUT_MS) {
                return FW_ERR_TIMEOUT;
            }
        }
        usart_ll_tx(u, p[i]);
    }
    return FW_OK;
}

enum fw_status uart_flush(USART_TypeDef *u)
{
    uint32_t start = millis();
    while (!usart_ll_tx_done(u)) {
        if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}

enum fw_status uart_dma_tx(USART_TypeDef *u, uint32_t route, const void *data, size_t len)
{
    uint32_t cr3 = u->CR3;
    u->CR3 = cr3 & ~USART_CR3_DMAT; /* no request before TC is clear */
    enum fw_status st = dma_start(route, usart_ll_tx_reg(u), data, len,
                                  DMA_TO_PERIPH | DMA_MEM_INC);
    if (st != FW_OK) {
        u->CR3 = cr3;
        return st;
    }
    /* A TC left over from earlier would let uart_flush() return at once. */
    usart_ll_tx_done_clear(u);
    u->CR3 |= USART_CR3_DMAT;
    dma_request_owner(route, &u->CR3, USART_CR3_DMAT);
    return FW_OK;
}

enum fw_status uart_dma_rx(USART_TypeDef *u, uint32_t route, void *buf, size_t len, uint32_t flags)
{
    uart_rx_stop(u); /* the interrupt must not take bytes away */
    usart_ll_rx_clear(u);
    enum fw_status st = dma_start(route, usart_ll_rx_reg(u), buf, len,
                                  DMA_FROM_PERIPH | DMA_MEM_INC | flags);
    if (st == FW_OK) {
        u->CR3 |= USART_CR3_DMAR;
        dma_request_owner(route, &u->CR3, USART_CR3_DMAR);
    }
    return st;
}

void uart_dma_stop(USART_TypeDef *u, uint32_t tx_route, uint32_t rx_route)
{
    u->CR3 &= ~(USART_CR3_DMAT | USART_CR3_DMAR);
    /* The channels may be shared: one that has gone to another peripheral since
     * is not ours to stop. */
    if (dma_request_owned(tx_route, &u->CR3)) {
        dma_stop(tx_route);
    }
    if (dma_request_owned(rx_route, &u->CR3)) {
        dma_stop(rx_route);
    }
}

int uart_getc(USART_TypeDef *u)
{
    struct uart_rx *p = port_of(u);
    if (!p || !p->buf) {
        return usart_ll_rx_irq(u); /* same flag handling, polled */
    }
    if (p->tail == p->head) {
        return -1;
    }
    uint8_t c = p->buf[p->tail & p->mask];
    __COMPILER_BARRIER(); /* read it before the interrupt may reuse the slot */
    p->tail++;
    return c;
}

enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len)
{
    uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        uint32_t start = millis();
        int c;
        while ((c = uart_getc(u)) < 0) {
            if (millis() - start >= CFG_IO_TIMEOUT_MS) {
                return FW_ERR_TIMEOUT;
            }
        }
        p[i] = (uint8_t)c;
    }
    return FW_OK;
}
