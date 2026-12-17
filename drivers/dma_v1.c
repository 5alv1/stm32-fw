/* dma_v1.c - channels with CCR/CNDTR/CPAR/CMAR (F0, G0, L4, L5). chip.h says where
 * they are and how a request reaches them (CHIP_DMA_*). */
#include "dma_ll.h"

/* Only meaningful on chips whose chip.h says FW_DMA_VERSION == 1; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_DMA_VERSION == 1

#define CTRL(r)    CHIP_DMA(DMA_ROUTE_CTRL(r))
#define CHANNEL(r) CHIP_DMA_CHANNEL(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r))
/* ISR/IFCR hold four flags per channel; channels count from 1. */
#define SHIFT(r)   ((DMA_ROUTE_CH(r) - 1u) * 4u)

enum fw_status dma_ll_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                            uint32_t flags, bool irq)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    DMA_Channel_TypeDef *ch = CHANNEL(route);
    uint32_t size = (flags & DMA_32BIT) ? 2u : (flags & DMA_16BIT) ? 1u : 0u;

    ch->CCR = 0;
    CTRL(route)->IFCR = 0xFu << SHIFT(route);
    CHIP_DMA_SELECT(DMA_ROUTE_CTRL(route), DMA_ROUTE_CH(route), DMA_ROUTE_REQ(route));
    ch->CNDTR = (uint32_t)count;
    ch->CPAR = (uint32_t)(uintptr_t)periph;
    CHIP_DMA_CMAR(ch) = (uint32_t)(uintptr_t)mem;
    ch->CCR = (size << DMA_CCR_PSIZE_Pos) | (size << DMA_CCR_MSIZE_Pos) |
              ((flags & DMA_TO_PERIPH) ? DMA_CCR_DIR : 0u) |
              ((flags & DMA_MEM_INC) ? DMA_CCR_MINC : 0u) |
              ((flags & DMA_CIRCULAR) ? DMA_CCR_CIRC : 0u) |
              (irq ? DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_TEIE : 0u);
    ch->CCR |= DMA_CCR_EN;
    return FW_OK;
}

uint32_t dma_ll_take_events(uint32_t route)
{
    uint32_t f = (CTRL(route)->ISR >> SHIFT(route)) &
                 (DMA_ISR_TCIF1 | DMA_ISR_HTIF1 | DMA_ISR_TEIF1);
    if (f) {
        CTRL(route)->IFCR = f << SHIFT(route);
    }
    return ((f & DMA_ISR_HTIF1) ? DMA_EV_HALF : 0u) | ((f & DMA_ISR_TCIF1) ? DMA_EV_DONE : 0u) |
           ((f & DMA_ISR_TEIF1) ? DMA_EV_ERROR : 0u);
}

size_t dma_ll_remaining(uint32_t route)
{
    return CHANNEL(route)->CNDTR;
}

uint32_t dma_ll_progress(uint32_t route)
{
    return CHANNEL(route)->CNDTR;
}

enum fw_status dma_ll_stop(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    CHANNEL(route)->CCR &= ~DMA_CCR_EN;
    return FW_OK; /* EN clears at once; the channel has no burst to finish */
}

void dma_ll_clear(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    CTRL(route)->IFCR = 0xFu << SHIFT(route);
}

void dma_ll_irq_off(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    CHANNEL(route)->CCR &= ~(DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_TEIE);
}

IRQn_Type dma_ll_irqn(uint32_t route)
{
    return CHIP_DMA_IRQN(DMA_ROUTE_CTRL(route), DMA_ROUTE_CH(route));
}

#endif
