/* dma_v3.c - GPDMA (G5, H5, U5). Circular transfers are a linked list of one
 * node that reloads the count and both addresses. */
#include "dma_ll.h"

/* Only meaningful on chips whose chip.h says FW_DMA_VERSION == 3; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_DMA_VERSION == 3

#define CHANNEL(r) CHIP_DMA_CHANNEL(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r))

#define ALL_FLAGS                                                                      \
    (DMA_CFCR_TCF | DMA_CFCR_HTF | DMA_CFCR_DTEF | DMA_CFCR_ULEF | DMA_CFCR_USEF |     \
     DMA_CFCR_SUSPF | DMA_CFCR_TOF)
#define ERROR_FLAGS (DMA_CSR_DTEF | DMA_CSR_ULEF | DMA_CSR_USEF)

/* CBR1, CSAR, CDAR, CLLR as the controller loads them. 16-byte aligned, so a
 * node never crosses the 64 KB boundary CLBAR cannot span. */
static uint32_t nodes[2][8][4] __attribute__((aligned(16)));

enum fw_status dma_ll_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                            uint32_t flags, bool irq)
{
    DMA_Channel_TypeDef *ch = CHANNEL(route);
    uint32_t log2 = (flags & DMA_32BIT) ? 2u : (flags & DMA_16BIT) ? 1u : 0u;
    bool out = (flags & DMA_TO_PERIPH) != 0u;
    uint32_t bytes = (uint32_t)count << log2;
    uint32_t src = (uint32_t)(uintptr_t)(out ? mem : (const void *)periph);
    uint32_t dst = (uint32_t)(uintptr_t)(out ? (const void *)periph : mem);
    uint32_t inc = (flags & DMA_MEM_INC) ? (out ? DMA_CTR1_SINC : DMA_CTR1_DINC) : 0u;

    ch->CCR = DMA_CCR_RESET;
    ch->CFCR = ALL_FLAGS;
    ch->CTR1 = (log2 << DMA_CTR1_SDW_LOG2_Pos) | (log2 << DMA_CTR1_DDW_LOG2_Pos) | inc;
    /* DREQ: the request comes from the destination. */
    ch->CTR2 = (DMA_ROUTE_REQ(route) << DMA_CTR2_REQSEL_Pos) | (out ? DMA_CTR2_DREQ : 0u);
    ch->CBR1 = bytes;
    ch->CSAR = src;
    ch->CDAR = dst;
    ch->CLLR = 0;
    if (flags & DMA_CIRCULAR) {
        uint32_t *node = nodes[DMA_ROUTE_CTRL(route) - 1u][DMA_ROUTE_CH(route)];
        uint32_t at = (uint32_t)(uintptr_t)node;
        uint32_t link = DMA_CLLR_UB1 | DMA_CLLR_USA | DMA_CLLR_UDA | DMA_CLLR_ULL |
                        (at & DMA_CLLR_LA);
        node[0] = bytes;
        node[1] = src;
        node[2] = dst;
        node[3] = link;
        __DSB();
        ch->CLBAR = at & 0xFFFF0000u;
        ch->CLLR = link;
    }
    ch->CCR = irq ? DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_DTEIE | DMA_CCR_ULEIE | DMA_CCR_USEIE
                  : 0u;
    ch->CCR |= DMA_CCR_EN;
    return FW_OK;
}

uint32_t dma_ll_take_events(uint32_t route)
{
    DMA_Channel_TypeDef *ch = CHANNEL(route);
    uint32_t f = ch->CSR & (DMA_CSR_TCF | DMA_CSR_HTF | ERROR_FLAGS);
    if (f) {
        ch->CFCR = f; /* same bit positions */
    }
    return ((f & DMA_CSR_HTF) ? DMA_EV_HALF : 0u) | ((f & DMA_CSR_TCF) ? DMA_EV_DONE : 0u) |
           ((f & ERROR_FLAGS) ? DMA_EV_ERROR : 0u);
}

uint32_t dma_ll_progress(uint32_t route)
{
    /* BNDT counts what was read from the source, which runs ahead by up to a
     * FIFO: once it is 0, only the FIFO level still moves. */
    DMA_Channel_TypeDef *ch = CHANNEL(route);
    return (ch->CBR1 & DMA_CBR1_BNDT) | (ch->CSR & DMA_CSR_FIFOL);
}

size_t dma_ll_remaining(uint32_t route)
{
    DMA_Channel_TypeDef *ch = CHANNEL(route);
    uint32_t log2 = (ch->CTR1 >> DMA_CTR1_SDW_LOG2_Pos) & 3u;
    return (ch->CBR1 & DMA_CBR1_BNDT) >> log2;
}

/* RM0514 16.4.4: RESET only acts on a channel in a steady state: suspended
 * (SUSPF = IDLEF = EN = 1, DRAININGF = 0) or disabled (IDLEF = 1, EN = 0). A
 * channel that finishes while it is being suspended clears EN on its own. */
enum fw_status dma_ll_stop(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    DMA_Channel_TypeDef *ch = CHANNEL(route);
    if (!(ch->CCR & DMA_CCR_EN)) {
        return FW_OK; /* finished (or never started): nothing to wait for */
    }
    /* Suspend first: resetting a busy channel loses the bus transfer. */
    ch->CCR |= DMA_CCR_SUSP;
    uint32_t start = millis();
    for (;;) {
        uint32_t csr = ch->CSR;
        bool on = ch->CCR & DMA_CCR_EN;
        if (on ? (csr & (DMA_CSR_SUSPF | DMA_CSR_IDLEF | DMA_CSR_DRAININGF)) ==
                     (DMA_CSR_SUSPF | DMA_CSR_IDLEF)
               : (csr & DMA_CSR_IDLEF) != 0u) {
            break;
        }
        if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT; /* not in a steady state: RESET would do nothing safe */
        }
    }
    ch->CCR = DMA_CCR_RESET;
    return FW_OK;
}

void dma_ll_clear(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    CHANNEL(route)->CFCR = ALL_FLAGS;
}

void dma_ll_irq_off(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    CHANNEL(route)->CCR &=
        ~(DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_DTEIE | DMA_CCR_ULEIE | DMA_CCR_USEIE);
}

IRQn_Type dma_ll_irqn(uint32_t route)
{
    return CHIP_DMA_IRQN(DMA_ROUTE_CTRL(route), DMA_ROUTE_CH(route));
}

#endif
