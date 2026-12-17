/* dma_v2.c - streams with a channel (request) selector (F2, F4, F7). */
#include "dma_ll.h"

/* Only meaningful on chips whose chip.h says FW_DMA_VERSION == 2; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_DMA_VERSION == 2

#define CTRL(r)   CHIP_DMA(DMA_ROUTE_CTRL(r))
#define STREAM(r) CHIP_DMA_STREAM(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r))

/* Where a stream's six flag bits start in LISR/HISR and LIFCR/HIFCR. */
static unsigned flag_shift(unsigned stream)
{
    static const uint8_t shift[4] = {0u, 6u, 16u, 22u};
    return shift[stream & 3u];
}

enum fw_status dma_ll_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                            uint32_t flags, bool irq)
{
    DMA_Stream_TypeDef *s = STREAM(route);
    uint32_t size = (flags & DMA_32BIT) ? 2u : (flags & DMA_16BIT) ? 1u : 0u;

    /* dma_ll_stop() came first; a stream stays enabled until its burst ends. */
    if (fw_wait_clear(&s->CR, DMA_SxCR_EN) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    dma_ll_clear(route);
    s->NDTR = (uint32_t)count;
    s->PAR = (uint32_t)(uintptr_t)periph;
    s->M0AR = (uint32_t)(uintptr_t)mem;
    s->FCR = 0; /* direct mode */
    /* DIR: 00 from the peripheral, 01 to it. */
    s->CR = (DMA_ROUTE_REQ(route) << DMA_SxCR_CHSEL_Pos) |
            (size << DMA_SxCR_PSIZE_Pos) | (size << DMA_SxCR_MSIZE_Pos) |
            ((flags & DMA_TO_PERIPH) ? DMA_SxCR_DIR_0 : 0u) |
            ((flags & DMA_MEM_INC) ? DMA_SxCR_MINC : 0u) |
            ((flags & DMA_CIRCULAR) ? DMA_SxCR_CIRC : 0u) |
            (irq ? DMA_SxCR_TCIE | DMA_SxCR_HTIE | DMA_SxCR_TEIE : 0u);
    s->CR |= DMA_SxCR_EN;
    return FW_OK;
}

uint32_t dma_ll_take_events(uint32_t route)
{
    unsigned n = DMA_ROUTE_CH(route);
    uint32_t isr = n < 4u ? CTRL(route)->LISR : CTRL(route)->HISR;
    /* TEIF, HTIF, TCIF of stream 0, which has its flags at bit 0. */
    uint32_t f = (isr >> flag_shift(n)) & (DMA_LISR_TCIF0 | DMA_LISR_HTIF0 | DMA_LISR_TEIF0);
    if (f) {
        if (n < 4u) {
            CTRL(route)->LIFCR = f << flag_shift(n);
        } else {
            CTRL(route)->HIFCR = f << flag_shift(n);
        }
    }
    return ((f & DMA_LISR_HTIF0) ? DMA_EV_HALF : 0u) | ((f & DMA_LISR_TCIF0) ? DMA_EV_DONE : 0u) |
           ((f & DMA_LISR_TEIF0) ? DMA_EV_ERROR : 0u);
}

size_t dma_ll_remaining(uint32_t route)
{
    return STREAM(route)->NDTR;
}

uint32_t dma_ll_progress(uint32_t route)
{
    return STREAM(route)->NDTR;
}

enum fw_status dma_ll_stop(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    bool running = STREAM(route)->CR & DMA_SxCR_EN;
    if (!running) {
        return FW_OK; /* a transfer that ended by itself keeps its flags */
    }
    /* Switching a stream off sets TCIF (RM0368 9.3.14), which would read as a
     * finished transfer: no interrupt for it, and the flags go once EN is 0. */
    STREAM(route)->CR &= ~(DMA_SxCR_EN | DMA_SxCR_TCIE | DMA_SxCR_HTIE | DMA_SxCR_TEIE);
    /* The item in flight is still moved; EN reads 1 until it has been. */
    enum fw_status st = fw_wait_clear(&STREAM(route)->CR, DMA_SxCR_EN);
    if (st == FW_OK) {
        dma_ll_clear(route);
    }
    return st;
}

void dma_ll_clear(uint32_t route)
{
    unsigned n = DMA_ROUTE_CH(route);
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    /* TCIF, HTIF, TEIF, DMEIF, FEIF: 0x3D, of stream 0 and shifted. */
    if (n < 4u) {
        CTRL(route)->LIFCR = 0x3Du << flag_shift(n);
    } else {
        CTRL(route)->HIFCR = 0x3Du << flag_shift(n);
    }
}

void dma_ll_irq_off(uint32_t route)
{
    CHIP_DMA_CLK_ENABLE(DMA_ROUTE_CTRL(route));
    STREAM(route)->CR &= ~(DMA_SxCR_TCIE | DMA_SxCR_HTIE | DMA_SxCR_TEIE);
}

IRQn_Type dma_ll_irqn(uint32_t route)
{
    return CHIP_DMA_IRQN(DMA_ROUTE_CTRL(route), DMA_ROUTE_CH(route));
}

#endif
