/* DMA (drivers/dma*.c) and the UART, SPI and ADC calls on top of it. The first
 * part is the view of each controller version; the tests below it are shared. */
#include "adc.h"
#include "dac.h"
#include "../../drivers/dma_ll.h"
#include "dma.h"
#include "sim.h"
#include "spi.h"
#include "uart.h"

#define ADDR(p) ((uint32_t)(uintptr_t)(p))
#ifdef DAC_SWTRGR_SWTRIG1 /* the G5 header's spelling */
#define SWTRIGR_REG SWTRGR
#define SWTRIG1_BIT DAC_SWTRGR_SWTRIG1
#define SWTRIG2_BIT DAC_SWTRGR_SWTRIG2
#else
#define SWTRIGR_REG SWTRIGR
#define SWTRIG1_BIT DAC_SWTRIGR_SWTRIG1
#define SWTRIG2_BIT DAC_SWTRIGR_SWTRIG2
#endif

struct xfer {
    uint32_t mem, periph, count, request;
    bool on, out, inc, circular, irq;
};

#if FW_DMA_VERSION == 1
#define CH(r)    CHIP_DMA_CHANNEL(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r))
#define SHIFT(r) ((DMA_ROUTE_CH(r) - 1u) * 4u)
static struct xfer look(uint32_t r)
{
    DMA_Channel_TypeDef *c = CH(r);
    struct xfer x = {.mem = CHIP_DMA_CMAR(c), .periph = c->CPAR, .count = c->CNDTR,
                     .on = c->CCR & DMA_CCR_EN, .out = c->CCR & DMA_CCR_DIR,
                     .inc = c->CCR & DMA_CCR_MINC, .circular = c->CCR & DMA_CCR_CIRC,
                     .irq = c->CCR & DMA_CCR_TCIE};
#ifdef DMAMUX1_Channel0
    unsigned mux = (DMA_ROUTE_CTRL(r) - 1u) * 8u + DMA_ROUTE_CH(r) - 1u;
    x.request = (DMAMUX1_Channel0 + mux)->CCR;
#else
    x.request = DMA_ROUTE_REQ(r); /* fixed wiring */
#endif
    return x;
}
static void flags(uint32_t r, uint32_t ev)
{
    uint32_t f = ((ev & DMA_EV_DONE) ? DMA_ISR_TCIF1 : 0u) |
                 ((ev & DMA_EV_HALF) ? DMA_ISR_HTIF1 : 0u) |
                 ((ev & DMA_EV_ERROR) ? DMA_ISR_TEIF1 : 0u);
    HW(CHIP_DMA(DMA_ROUTE_CTRL(r))->ISR) = f << SHIFT(r);
}
static void progress(uint32_t r) { CH(r)->CNDTR--; }

#elif FW_DMA_VERSION == 2
#define ST(r) CHIP_DMA_STREAM(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r))
static struct xfer look(uint32_t r)
{
    DMA_Stream_TypeDef *s = ST(r);
    return (struct xfer){.mem = s->M0AR, .periph = s->PAR, .count = s->NDTR,
                         .request = (s->CR & DMA_SxCR_CHSEL) >> DMA_SxCR_CHSEL_Pos,
                         .on = s->CR & DMA_SxCR_EN, .out = s->CR & DMA_SxCR_DIR_0,
                         .inc = s->CR & DMA_SxCR_MINC, .circular = s->CR & DMA_SxCR_CIRC,
                         .irq = s->CR & DMA_SxCR_TCIE};
}
static void flags(uint32_t r, uint32_t ev)
{
    static const uint8_t shift[4] = {0, 6, 16, 22};
    unsigned n = DMA_ROUTE_CH(r);
    uint32_t f = ((ev & DMA_EV_DONE) ? DMA_LISR_TCIF0 : 0u) |
                 ((ev & DMA_EV_HALF) ? DMA_LISR_HTIF0 : 0u) |
                 ((ev & DMA_EV_ERROR) ? DMA_LISR_TEIF0 : 0u);
    DMA_TypeDef *d = CHIP_DMA(DMA_ROUTE_CTRL(r));
    if (n < 4u) {
        HW(d->LISR) = f << shift[n & 3u];
    } else {
        HW(d->HISR) = f << shift[n & 3u];
    }
}
static void progress(uint32_t r) { ST(r)->NDTR--; }

#else
#define CH(r) CHIP_DMA_CHANNEL(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r))
static struct xfer look(uint32_t r)
{
    DMA_Channel_TypeDef *c = CH(r);
    bool out = c->CTR2 & DMA_CTR2_DREQ;
    return (struct xfer){.mem = out ? c->CSAR : c->CDAR, .periph = out ? c->CDAR : c->CSAR,
                         .count = (c->CBR1 & DMA_CBR1_BNDT) >>
                                  ((c->CTR1 >> DMA_CTR1_SDW_LOG2_Pos) & 3u),
                         .request = (c->CTR2 & DMA_CTR2_REQSEL) >> DMA_CTR2_REQSEL_Pos,
                         .on = c->CCR & DMA_CCR_EN, .out = out,
                         .inc = c->CTR1 & (out ? DMA_CTR1_SINC : DMA_CTR1_DINC),
                         .circular = c->CLLR != 0u, .irq = c->CCR & DMA_CCR_TCIE};
}
static void flags(uint32_t r, uint32_t ev)
{
    HW(CH(r)->CSR) = ((ev & DMA_EV_DONE) ? DMA_CSR_TCF : 0u) |
                     ((ev & DMA_EV_HALF) ? DMA_CSR_HTF : 0u) |
                     ((ev & DMA_EV_ERROR) ? DMA_CSR_DTEF : 0u);
}
static void progress(uint32_t r) { CH(r)->CBR1--; }
#endif

/* The handler that serves USART1's transmit channel. */
#if defined(STM32F030x8)
#define TX_ISR DMA1_Channel2_3_IRQHandler
#elif defined(STM32F401xE)
#define TX_ISR DMA2_Stream7_IRQHandler
#elif defined(STM32G071xx)
#define TX_ISR DMA1_Ch4_7_DMAMUX1_OVR_IRQHandler
#elif defined(STM32L552xx)
#define TX_ISR DMA1_Channel6_IRQHandler
#else
#define TX_ISR GPDMA1_CH5_IRQHandler
#endif
void TX_ISR(void);

#if FW_USART_VERSION == 1
#define TXREG USART1->DR
#define RXREG USART1->DR
#else
#define TXREG USART1->TDR
#define RXREG USART1->RDR
#endif

static uint32_t got_events, got_calls;
static uint32_t moving; /* route that advances while being waited for */
static int moves;

static void on_tx(uint32_t ev)
{
    got_events = ev;
    got_calls++;
}

/* A handler that sends the next chunk, run where the interrupt would fire. */
static void send_next(uint32_t ev)
{
    if (ev & DMA_EV_DONE) {
        flags(UART_USART1_TX_DMA, 0);
        CHECK(uart_write_dma(UART_USART1, "next", 4u) == FW_OK);
        got_calls++;
    }
}
static void take_interrupt(void)
{
    sim_unmask = NULL;
    TX_ISR();
}

static void hardware(void);
/* The interrupt arrives between two looks at the channel, not at an unmask. */
static void finish_in_the_loop(void)
{
    static int calls;
    hardware();
    if (++calls == 5) {
        sim_hw = hardware;
        flags(UART_USART1_TX_DMA, DMA_EV_DONE);
        TX_ISR();
    }
}

#if FW_DMA_VERSION == 3
/* A slow UART draining the channel's FIFO, after the last source read. */
static void draining(void)
{
    static int calls;
    DMA_Channel_TypeDef *c = CH(UART_USART1_TX_DMA);
    hardware();
    if (++calls % 50 != 0) {
        return;
    }
    uint32_t level = (c->CSR & DMA_CSR_FIFOL) >> DMA_CSR_FIFOL_Pos;
    if (level > 1u) {
        HW(c->CSR) = (c->CSR & ~DMA_CSR_FIFOL) | (level - 1u) << DMA_CSR_FIFOL_Pos;
    } else {
        sim_hw = hardware;
        flags(UART_USART1_TX_DMA, DMA_EV_DONE);
    }
}
#endif

#if FW_DMA_VERSION == 3
/* The controller's answer to SUSP (and to RESET), for the routes the tests use. */
static bool suspends = true;
static uint32_t extra_csr; /* flags the channel sets together with SUSPF */
static void gpdma_model(uint32_t r)
{
    DMA_Channel_TypeDef *c = CH(r);
    if (c->CCR & DMA_CCR_RESET) {
        HW(c->CCR) = 0; /* EN, SUSP and RESET itself go */
        HW(c->CSR) = DMA_CSR_IDLEF;
    } else if ((c->CCR & DMA_CCR_SUSP) && suspends) {
        HW(c->CSR) |= DMA_CSR_SUSPF | DMA_CSR_IDLEF | extra_csr;
    } else if ((c->CCR & DMA_CCR_EN) && !(c->CCR & DMA_CCR_SUSP)) {
        HW(c->CSR) &= ~(DMA_CSR_SUSPF | DMA_CSR_IDLEF | DMA_CSR_DRAININGF); /* busy */
    }
}
#endif

static void hardware(void)
{
#if FW_DMA_VERSION == 3
    gpdma_model(UART_USART1_TX_DMA);
    gpdma_model(UART_USART1_RX_DMA);
    gpdma_model(SPI_SPI1_TX_DMA);
    gpdma_model(SPI_SPI1_RX_DMA);
    gpdma_model(ADC_ADC1_DMA);
#if FW_DAC_VERSION
    gpdma_model(DAC_DAC1_CH1_DMA);
#endif
#endif
    if (moving && moves > 0) {
        progress(moving);
        if (--moves == 0) {
            flags(moving, DMA_EV_DONE);
        }
    }
}

#if FW_DMA_VERSION == 2
static int busy; /* milliseconds a disabled stream still holds EN */
static void finishing(void)
{
    if (busy > 0) {
        DMA_Stream_TypeDef *s = ST(UART_USART1_TX_DMA);
        if (--busy > 0) {
            s->CR |= DMA_SxCR_EN;
        } else {
            s->CR &= ~DMA_SxCR_EN;
        }
    }
}
#endif

static uint8_t data[64], back[64];
static uint16_t samples[32];

int main(void)
{
    struct xfer x;
    sim_hw = hardware;

    /* ---- transmit, polled -------------------------------------------- */
    CHECK(uart_write_dma(UART_USART1, data, sizeof data) == FW_OK);
    x = look(UART_USART1_TX_DMA);
    CHECK(x.on && x.out && x.inc && !x.circular && !x.irq);
    CHECK(x.mem == ADDR(data) && x.periph == ADDR(&TXREG) && x.count == sizeof data);
    CHECK(x.request == DMA_ROUTE_REQ(UART_USART1_TX_DMA));
    CHECK(USART1->CR3 & USART_CR3_DMAT);
    CHECK(dma_remaining(UART_USART1_TX_DMA) == sizeof data);
    CHECK(dma_events(UART_USART1_TX_DMA) == 0u);
    flags(UART_USART1_TX_DMA, DMA_EV_DONE);
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK);
    /* A request left on would drive the next transfer on a shared F0 channel. */
    CHECK(!(USART1->CR3 & USART_CR3_DMAT));
    flags(UART_USART1_TX_DMA, 0);
    CHECK(dma_events(UART_USART1_TX_DMA) == DMA_EV_DONE); /* remembered */
    {
        /* So does another transfer starting on the channel without a wait. */
        uint32_t own = USART1->CR3;
        USART1->CR3 = own | USART_CR3_DMAT;
        dma_request_owner(UART_USART1_TX_DMA, &USART1->CR3, USART_CR3_DMAT);
        CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 4u, DMA_TO_PERIPH) == FW_OK);
        CHECK(!(USART1->CR3 & USART_CR3_DMAT));
        dma_stop(UART_USART1_TX_DMA);
        flags(UART_USART1_TX_DMA, 0);
    }
#if FW_DMA_VERSION == 2
    {
        /* Switching a running stream off sets TCIF: the stop clears it. */
        uint32_t r = UART_USART1_TX_DMA;
        unsigned n = DMA_ROUTE_CH(r);
        static const uint8_t shift[4] = {0u, 6u, 16u, 22u};
        DMA_TypeDef *c = CHIP_DMA(DMA_ROUTE_CTRL(r));
        ST(r)->CR |= DMA_SxCR_EN | DMA_SxCR_TCIE;
        HW(c->LIFCR) = 0;
        HW(c->HIFCR) = 0;
        dma_stop(r);
        CHECK((n < 4u ? c->LIFCR : c->HIFCR) == (0x3Du << shift[n & 3u]));
        CHECK(!(ST(r)->CR & (DMA_SxCR_EN | DMA_SxCR_TCIE)));
        /* One that ended by itself keeps its flags. */
        HW(c->LIFCR) = 0;
        HW(c->HIFCR) = 0;
        dma_stop(r);
        CHECK(c->LIFCR == 0u && c->HIFCR == 0u);
    }
#endif

    {
        /* uart_stop_dma() leaves a channel alone that another peripheral has
         * taken over, and stops one that is still the UART's. */
        static volatile uint32_t other;
        CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 4u, DMA_TO_PERIPH) == FW_OK);
        dma_request_owner(UART_USART1_TX_DMA, &other, 1u);
        uart_stop_dma(UART_USART1);
        CHECK(look(UART_USART1_TX_DMA).on);
        dma_stop(UART_USART1_TX_DMA);
        CHECK(uart_write_dma(UART_USART1, data, 4u) == FW_OK);
        uart_stop_dma(UART_USART1);
        CHECK(!look(UART_USART1_TX_DMA).on);
        flags(UART_USART1_TX_DMA, 0);
    }

    CHECK(uart_write_dma(UART_USART1, data, 4u) == FW_OK);
    CHECK(dma_events(UART_USART1_TX_DMA) == 0u); /* forgotten on a new start */
    flags(UART_USART1_TX_DMA, DMA_EV_ERROR);
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_ERR_BUS);
    flags(UART_USART1_TX_DMA, 0);

    CHECK(uart_write_dma(UART_USART1, data, 4u) == FW_OK);
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_ERR_TIMEOUT);
    CHECK(!look(UART_USART1_TX_DMA).on);

    /* A slow transfer that keeps moving is not a timeout. */
    CHECK(uart_write_dma(UART_USART1, data, 500u) == FW_OK);
    moving = UART_USART1_TX_DMA;
    moves = 400; /* four times CFG_IO_TIMEOUT_MS */
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK);
    moving = 0;
    flags(UART_USART1_TX_DMA, 0);

#if FW_DMA_VERSION == 3
    /* Everything read from memory, 32 bytes still leaving, far longer than the timeout. */
    CHECK(uart_write_dma(UART_USART1, data, 40u) == FW_OK);
    CH(UART_USART1_TX_DMA)->CBR1 &= ~DMA_CBR1_BNDT;
    HW(CH(UART_USART1_TX_DMA)->CSR) = 32u << DMA_CSR_FIFOL_Pos;
    sim_hw = draining;
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK);
    CHECK(sim_hw == hardware);
    flags(UART_USART1_TX_DMA, 0);
#endif

    /* uart_init() goes back to polled reception, also from DMA. */
    CHECK(uart_read_dma(UART_USART1, back, 4u) == FW_OK);
    CHECK(USART1->CR3 & USART_CR3_DMAR);
    uart_init(UART_USART1, 115200u);
    CHECK(!(USART1->CR3 & USART_CR3_DMAR));
    uart_stop_dma(UART_USART1);
    flags(UART_USART1_RX_DMA, 0);

    CHECK(uart_write_dma(UART_USART1, data, 0u) == FW_ERR_RANGE);
    CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 0x10000u, DMA_TO_PERIPH) == FW_ERR_RANGE);
    CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 0x8000u, DMA_16BIT) == FW_ERR_RANGE);

    /* ---- transmit, interrupt ----------------------------------------- */
    dma_on_event(UART_USART1_TX_DMA, 2u, on_tx);
    CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
    CHECK(look(UART_USART1_TX_DMA).irq);
    TX_ISR(); /* nothing pending: no call */
    CHECK(got_calls == 0u);
    flags(UART_USART1_TX_DMA, DMA_EV_HALF | DMA_EV_DONE);
    TX_ISR();
    flags(UART_USART1_TX_DMA, 0);
    CHECK(got_calls == 1u && got_events == (DMA_EV_HALF | DMA_EV_DONE));
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK); /* the handler took the flags */
    /* dma_events() and dma_wait() get to the flags before the interrupt does:
     * the handler is still owed the event, once, and its interrupt is pended. */
    {
        IRQn_Type irq = dma_ll_irqn(UART_USART1_TX_DMA);
        CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
        flags(UART_USART1_TX_DMA, DMA_EV_HALF);
        NVIC->ISPR[(uint32_t)irq >> 5] = 0;
        CHECK(dma_events(UART_USART1_TX_DMA) == DMA_EV_HALF);
        flags(UART_USART1_TX_DMA, 0);
        CHECK(NVIC->ISPR[(uint32_t)irq >> 5] & (1u << ((uint32_t)irq & 31u)));
        flags(UART_USART1_TX_DMA, DMA_EV_DONE);
        CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK);
        flags(UART_USART1_TX_DMA, 0);
        TX_ISR();
        CHECK(got_calls == 2u && got_events == (DMA_EV_HALF | DMA_EV_DONE));
        TX_ISR();
        CHECK(got_calls == 2u);

        /* The handler runs inside dma_wait() and starts the next transfer:
         * ending the finished one must not turn the new one's request off. */
        dma_on_event(UART_USART1_TX_DMA, 2u, send_next);
        CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
        flags(UART_USART1_TX_DMA, DMA_EV_DONE);
        sim_unmask = take_interrupt;
        CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK);
        CHECK(!sim_unmask && got_calls == 3u);
        CHECK(USART1->CR3 & USART_CR3_DMAT);
        dma_stop(UART_USART1_TX_DMA);
        flags(UART_USART1_TX_DMA, 0);
        /* The same with the handler running elsewhere in the wait. */
        CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
        sim_hw = finish_in_the_loop;
        CHECK(dma_wait(UART_USART1_TX_DMA) == FW_OK);
        CHECK(sim_hw == hardware && got_calls == 4u);
        CHECK(look(UART_USART1_TX_DMA).on);
        CHECK(USART1->CR3 & USART_CR3_DMAT);
        dma_stop(UART_USART1_TX_DMA);
        flags(UART_USART1_TX_DMA, 0);

        dma_on_event(UART_USART1_TX_DMA, 2u, on_tx);
        got_calls = 2u;

        /* A new start owes nothing of the old transfer. */
        CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
        flags(UART_USART1_TX_DMA, DMA_EV_DONE);
        CHECK(dma_events(UART_USART1_TX_DMA) == DMA_EV_DONE);
        flags(UART_USART1_TX_DMA, 0);
        CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 8u, DMA_TO_PERIPH | DMA_MEM_INC) == FW_OK);
        TX_ISR();
        CHECK(got_calls == 2u);
        dma_stop(UART_USART1_TX_DMA);
        flags(UART_USART1_TX_DMA, 0);
    }
    dma_on_event(UART_USART1_TX_DMA, 2u, NULL);

    /* ---- receive ----------------------------------------------------- */
    static uint8_t ring[16];
    uart_rx_start(UART_USART1, ring, 2u);
    CHECK(uart_read_dma_circular(UART_USART1, back, sizeof back) == FW_OK);
    x = look(UART_USART1_RX_DMA);
    CHECK(x.on && !x.out && x.inc && x.circular);
    CHECK(x.mem == ADDR(back) && x.periph == ADDR(&RXREG) && x.count == sizeof back);
    CHECK(x.request == DMA_ROUTE_REQ(UART_USART1_RX_DMA));
    CHECK(USART1->CR3 & USART_CR3_DMAR);
#if FW_DMA_VERSION == 3
    {
        const uint32_t *node = (const uint32_t *)(uintptr_t)(
            CH(UART_USART1_RX_DMA)->CLBAR | (CH(UART_USART1_RX_DMA)->CLLR & DMA_CLLR_LA));
        CHECK(node[0] == sizeof back && node[1] == ADDR(&RXREG) && node[2] == ADDR(back));
        CHECK(node[3] == CH(UART_USART1_RX_DMA)->CLLR); /* links to itself */
    }
#endif
    uart_stop_dma(UART_USART1);
    CHECK(!(USART1->CR3 & (USART_CR3_DMAR | USART_CR3_DMAT)));
#if FW_DMA_VERSION != 3 /* there a suspend and reset stop the channel */
    CHECK(!look(UART_USART1_RX_DMA).on);
#endif

    /* ---- SPI: two channels, receive armed as well as transmit ---------- */
    spi_init(SPI_SPI1, 1000000u, 0); /* a master: CSTART and TXC are for it */
    CHECK(spi_transfer_dma(SPI_SPI1, data, back, sizeof data) == FW_OK);
    x = look(SPI_SPI1_TX_DMA);
    CHECK(x.on && x.out && x.inc && x.mem == ADDR(data) && x.count == sizeof data);
    x = look(SPI_SPI1_RX_DMA);
    CHECK(x.on && !x.out && x.inc && x.mem == ADDR(back));
    CHECK(x.request == DMA_ROUTE_REQ(SPI_SPI1_RX_DMA));
#if FW_SPI_VERSION == 3
    CHECK((SPI1->CFG1 & (SPI_CFG1_TXDMAEN | SPI_CFG1_RXDMAEN)) ==
          (SPI_CFG1_TXDMAEN | SPI_CFG1_RXDMAEN));
    CHECK(SPI1->CR1 & SPI_CR1_CSTART);
#else
    CHECK((SPI1->CR2 & (SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN)) ==
          (SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN));
#endif
    flags(SPI_SPI1_RX_DMA, DMA_EV_DONE);
#if FW_SPI_VERSION == 3
    HW(SPI1->SR) = SPI_SR_TXC; /* the last frame is out: finish may switch SPE off */
#endif
    CHECK(spi_dma_wait(SPI_SPI1) == FW_OK);
    flags(SPI_SPI1_RX_DMA, 0);
#if FW_SPI_VERSION == 3
    CHECK(!(SPI1->CFG1 & (SPI_CFG1_TXDMAEN | SPI_CFG1_RXDMAEN)));
    CHECK(SPI1->CR1 & SPI_CR1_SPE);
#else
    CHECK(!(SPI1->CR2 & (SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN)));
#endif

    /* Without buffers one fixed byte is sent and received over and over. */
    CHECK(spi_transfer_dma(SPI_SPI1, NULL, NULL, 10u) == FW_OK);
    x = look(SPI_SPI1_TX_DMA);
    CHECK(!x.inc && *(const uint8_t *)(uintptr_t)x.mem == 0xFFu);
    CHECK(!look(SPI_SPI1_RX_DMA).inc);
    flags(SPI_SPI1_RX_DMA, DMA_EV_DONE);
#if FW_SPI_VERSION == 3
    HW(SPI1->SR) = SPI_SR_TXC;
#endif
    CHECK(spi_dma_wait(SPI_SPI1) == FW_OK);
    flags(SPI_SPI1_RX_DMA, 0);

#if FW_DMA_VERSION == 2
    /* Stopping waits until the stream is really off. */
    CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
    sim_hw = finishing;
    busy = 5;
    dma_stop(UART_USART1_TX_DMA);
    CHECK(busy == 0 && !look(UART_USART1_TX_DMA).on);
    sim_hw = hardware;
#endif

#if FW_DMA_VERSION == 3
    /* RESET only in a steady state: a channel that never suspends is reported,
     * and not reset behind the hardware's back. */
    CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
    suspends = false;
    CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 8u, DMA_TO_PERIPH | DMA_MEM_INC) ==
          FW_ERR_TIMEOUT);
    CHECK(CH(UART_USART1_TX_DMA)->CCR & DMA_CCR_EN);
    CHECK(!(CH(UART_USART1_TX_DMA)->CCR & DMA_CCR_RESET));
    /* Suspended but still draining its FIFO: not steady yet. */
    suspends = true;
    extra_csr = DMA_CSR_DRAININGF;
    CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 8u, DMA_TO_PERIPH | DMA_MEM_INC) ==
          FW_ERR_TIMEOUT);
    extra_csr = 0;
    HW(CH(UART_USART1_TX_DMA)->CSR) = 0;
    CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 8u, DMA_TO_PERIPH | DMA_MEM_INC) == FW_OK);
    /* It finishes by itself while being suspended: EN is gone, IDLEF is up; no
     * suspend request is waited for. */
    suspends = false;
    HW(CH(UART_USART1_TX_DMA)->CCR) &= ~DMA_CCR_EN;
    HW(CH(UART_USART1_TX_DMA)->CSR) |= DMA_CSR_IDLEF;
    CHECK(dma_start(UART_USART1_TX_DMA, &TXREG, data, 8u, DMA_TO_PERIPH | DMA_MEM_INC) == FW_OK);
    suspends = true;
    HW(CH(UART_USART1_TX_DMA)->CSR) = 0;
#endif

    /* A flag raised just before a restart belongs to the old transfer. */
    CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
    flags(UART_USART1_TX_DMA, DMA_EV_DONE);
    CHECK(uart_write_dma(UART_USART1, data, 8u) == FW_OK);
#if FW_DMA_VERSION == 1
    CHECK(CHIP_DMA(DMA_ROUTE_CTRL(UART_USART1_TX_DMA))->IFCR & (DMA_ISR_TCIF1 << SHIFT(UART_USART1_TX_DMA)));
#endif
    flags(UART_USART1_TX_DMA, 0); /* what the clear did on the chip */
    CHECK(dma_events(UART_USART1_TX_DMA) == 0u);
    CHECK(dma_wait(UART_USART1_TX_DMA) == FW_ERR_TIMEOUT);

    /* ---- ADC: circular, 16 bit --------------------------------------- */
#if FW_DMA_VERSION == 2
    CHECK(adc_init(ADC_ADC1) == FW_OK);
    CHECK(ADC1->CR2 & ADC_CR2_ADON);
#else
    HW(ADC1->ISR) = 0u;
#endif
    CHECK(adc_start_dma(ADC_ADC1, 4u, samples, 32u) == FW_OK);
    x = look(ADC_ADC1_DMA);
    CHECK(x.on && !x.out && x.inc && x.circular);
    CHECK(x.mem == ADDR(samples) && x.periph == ADDR(&ADC1->DR) && x.count == 32u);
    CHECK(x.request == DMA_ROUTE_REQ(ADC_ADC1_DMA));
#if FW_DMA_VERSION != 2
    CHECK(ADC1->CR & ADC_CR_ADSTART);
    /* A left-over overrun is cleared (written with 1), or it would block DMA. */
    CHECK(ADC1->ISR & ADC_ISR_OVR);
    /* Initialising again leaves a running ADC alone. */
    HW(ADC1->CR) |= ADC_CR_ADEN;
    uint32_t cr = ADC1->CR;
    CHECK(adc_init(ADC_ADC1) == FW_OK);
    CHECK(ADC1->CR == cr);
    HW(ADC1->CR) &= ~ADC_CR_ADSTART; /* so that stopping does not wait */
#else
    CHECK((ADC1->CR2 & (ADC_CR2_DMA | ADC_CR2_CONT)) == (ADC_CR2_DMA | ADC_CR2_CONT));
    /* Initialising again leaves a running ADC alone. */
    CHECK(adc_init(ADC_ADC1) == FW_OK);
    CHECK((ADC1->CR2 & (ADC_CR2_DMA | ADC_CR2_CONT)) == (ADC_CR2_DMA | ADC_CR2_CONT));
#endif
#if FW_DMA_VERSION == 2
    HW(ADC1->SR) = ADC_SR_EOC | ADC_SR_OVR; /* the conversion that was running */
#endif
    CHECK(adc_stop_dma(ADC_ADC1) == FW_OK);
#if FW_DMA_VERSION == 2
    /* Still on for adc_read(), streaming off, and no stale flag to answer it. */
    CHECK(ADC1->CR2 & ADC_CR2_ADON);
    CHECK(!(ADC1->CR2 & (ADC_CR2_DMA | ADC_CR2_CONT)));
    CHECK(ADC1->SR == 0u);
#endif

    /* ---- a handler removed while the transfer runs -------------------- */
    dma_on_event(ADC_ADC1_DMA, 2u, on_tx);
    CHECK(adc_start_dma(ADC_ADC1, 4u, samples, 32u) == FW_OK);
    CHECK(look(ADC_ADC1_DMA).irq);
    dma_on_event(ADC_ADC1_DMA, 2u, NULL);
    x = look(ADC_ADC1_DMA);
    CHECK(!x.irq && x.on && x.circular); /* quiet, and still running */
    flags(ADC_ADC1_DMA, DMA_EV_HALF);
    CHECK(dma_events(ADC_ADC1_DMA) == DMA_EV_HALF); /* polled again */
    flags(ADC_ADC1_DMA, 0);

#if FW_DAC_VERSION
    /* ---- DAC: triggered, from memory ---------------------------------- */
#ifdef DAC_TRIG_TIM_TIM6
#define DAC_TRIG_TIM_TIM6_OR_2 DAC_TRIG_TIM_TIM6
#else
#define DAC_TRIG_TIM_TIM6_OR_2 DAC_TRIG_TIM_TIM2
#endif
    static const uint16_t wave[16] = {0, 100, 200, 4095};
    dac_init(DAC_DAC1, 1u);
    /* No trigger: every write would ask for a sample. */
    CHECK(dac_start_dma(DAC_DAC1, 1, wave, 16u, DAC_DMA_CIRCULAR) == FW_ERR_RANGE);
    CHECK(!look(DAC_DAC1_CH1_DMA).on && !(DAC1->CR & DAC_CR_DMAEN1));
    CHECK(dac_trigger_now(DAC1, 1u) == FW_ERR_RANGE);
    dac_trigger(DAC_DAC1, 1u, DAC_TRIG_TIM_TIM6_OR_2);
    CHECK((DAC1->CR & DAC_CR_EN1) && (DAC1->CR & DAC_CR_TEN1));
    CHECK(((DAC1->CR & DAC_CR_TSEL1) >> DAC_CR_TSEL1_Pos) == DAC_TRIG_TIM_TIM6_OR_2);
    CHECK(dac_trigger_now(DAC1, 1u) == FW_ERR_RANGE); /* a timer's, not software */
    HW(DAC1->SR) = DAC_SR_DMAUDR1; /* left from before */
    CHECK(dac_start_dma(DAC_DAC1, 1, wave, 16u, DAC_DMA_CIRCULAR) == FW_OK);
    x = look(DAC_DAC1_CH1_DMA);
    CHECK(x.on && x.out && x.inc && x.circular);
    CHECK(x.mem == ADDR(wave) && x.periph == ADDR(&DAC1->DHR12R1) && x.count == 16u);
    CHECK(x.request == DMA_ROUTE_REQ(DAC_DAC1_CH1_DMA));
    CHECK(DAC1->CR & DAC_CR_DMAEN1);
    HW(DAC1->SR) = DAC_SR_DMAUDR1;
    CHECK(dac_dma_underrun(DAC1, 1u));
    dac_stop_dma(DAC_DAC1, 1);
    CHECK(!(DAC1->CR & DAC_CR_DMAEN1) && !look(DAC_DAC1_CH1_DMA).on);
    CHECK(DAC1->SR & DAC_SR_DMAUDR1); /* written 1 to clear it */
    CHECK(dac_start_dma(DAC_DAC1, 1, wave, 4u, DAC_DMA_ONCE) == FW_OK);
    CHECK(!look(DAC_DAC1_CH1_DMA).circular);
    dac_stop_dma(DAC_DAC1, 1);
    /* Software trigger. */
    dac_trigger(DAC_DAC1, 1u, DAC_TRIG_SOFTWARE);
    CHECK((DAC1->CR & (DAC_CR_TEN1 | DAC_CR_TSEL1)) == DAC_CR_TEN1);
    CHECK(dac_trigger_now(DAC1, 1u) == FW_OK);
    CHECK(DAC1->SWTRIGR_REG == SWTRIG1_BIT);
    /* No trigger again, and channel 2's fields are not touched. */
    HW(DAC1->CR) |= DAC_CR_TEN1 << 16;
    dac_trigger(DAC_DAC1, 1u, DAC_TRIG_NONE);
    CHECK(!(DAC1->CR & (DAC_CR_TEN1 | DAC_CR_TSEL1)) && (DAC1->CR & DAC_CR_EN1));
    CHECK(DAC1->CR & (DAC_CR_TEN1 << 16));
#if DAC_DAC1_CHANNELS == 2
    dac_init(DAC_DAC1, 2u);
    dac_trigger(DAC_DAC1, 2u, DAC_TRIG_SOFTWARE);
    CHECK((DAC1->CR & (DAC_CR_TEN2 | DAC_CR_TSEL2)) == DAC_CR_TEN2);
    CHECK(dac_trigger_now(DAC1, 2u) == FW_OK);
    CHECK(DAC1->SWTRIGR_REG == SWTRIG2_BIT);
    CHECK(dac_start_dma(DAC_DAC1, 2, wave, 16u, DAC_DMA_ONCE) == FW_OK);
    x = look(DAC_DAC1_CH2_DMA);
    CHECK(x.on && x.periph == ADDR(&DAC1->DHR12R2) && DAC1->CR & DAC_CR_DMAEN2);
    CHECK(x.request == DMA_ROUTE_REQ(DAC_DAC1_CH2_DMA));
    dac_stop_dma(DAC_DAC1, 2);
    CHECK(!(DAC1->CR & DAC_CR_DMAEN2));
#endif
#endif
    return 0;
}
