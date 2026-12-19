/* i2s_v1.c - I2S on the SPI with I2SCFGR/I2SPR and a 16-bit data register
 * (F4, G0; the F0x1/x2 and F1/F3 have the same block). Compared with ST's
 * stm32f4xx_hal_i2s.c and stm32g0xx_hal_i2s.c: HAL_I2S_Init (clear, I2SPR,
 * I2SCFGR), HAL_I2S_Transmit_DMA/Receive_DMA (DMA, then xxDMAEN, then I2SE; a
 * 24 or 32-bit sample is two half-words). */
#include "i2s.h"

void i2s_setup(SPI_TypeDef *s, uint32_t mode, uint32_t standard, uint32_t format, uint32_t div,
               uint32_t odd)
{
    /* The divider means nothing to a target; keep the reset value 2. */
    if (!(mode & 2u)) {
        div = 2u;
        odd = 0u;
    }
    uint32_t datlen = format == I2S_24 ? 1u : format == I2S_32 ? 2u : 0u;
    uint32_t chlen = format == I2S_16 ? 0u : SPI_I2SCFGR_CHLEN;

    s->I2SCFGR = 0; /* I2SE = 0, I2SMOD = 0 */
    s->CR2 = 0;
    s->I2SPR = (div << SPI_I2SPR_I2SDIV_Pos) | (odd << SPI_I2SPR_ODD_Pos) |
               ((mode & I2S_MCLK_OUT) ? SPI_I2SPR_MCKOE : 0u);
    s->I2SCFGR = SPI_I2SCFGR_I2SMOD | ((mode & I2S_MODE_MASK) << SPI_I2SCFGR_I2SCFG_Pos) |
                 (standard << SPI_I2SCFGR_I2SSTD_Pos) | (datlen << SPI_I2SCFGR_DATLEN_Pos) | chlen |
                 ((mode & I2S_CK_HIGH) ? SPI_I2SCFGR_CKPOL : 0u);
}

static bool is_tx(SPI_TypeDef *s)
{
    /* I2SCFG: 00 target TX, 01 target RX, 10 controller TX, 11 controller RX. */
    return !((s->I2SCFGR >> SPI_I2SCFGR_I2SCFG_Pos) & 1u);
}

/* A 24 or 32-bit sample takes two half-words of the data register. */
static uint32_t halfwords(SPI_TypeDef *s)
{
    return (s->I2SCFGR & SPI_I2SCFGR_DATLEN) ? 2u : 1u;
}

enum fw_status i2s_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, void *buf,
                             size_t nsamples, uint32_t flags)
{
    bool tx = is_tx(s);
    if (nsamples == 0u || nsamples > 0xFFFFu / halfwords(s)) {
        return FW_ERR_RANGE;
    }
    if (!tx) {
        /* Clear a stale overrun: read DR, then SR (HAL_I2S_Receive_DMA). */
        (void)s->DR;
        (void)s->SR;
    }
    enum fw_status st = dma_start(tx ? tx_route : rx_route, &s->DR, buf, nsamples * halfwords(s),
                                  (tx ? DMA_TO_PERIPH : DMA_FROM_PERIPH) | DMA_MEM_INC |
                                      DMA_16BIT | (flags & DMA_CIRCULAR));
    if (st == FW_OK) {
        s->CR2 |= tx ? SPI_CR2_TXDMAEN : SPI_CR2_RXDMAEN;
        s->I2SCFGR |= SPI_I2SCFGR_I2SE;
    }
    return st;
}

/* The end of a transmission as ST's I2S documentation has it (not as a line of
 * HAL_I2S_DMAStop, which only disables): the data register is empty (TXE),
 * then the shift register (BSY clear), then I2SE = 0. */
static enum fw_status shut(SPI_TypeDef *s, uint32_t route)
{
    bool tx = is_tx(s);
    s->CR2 &= ~(SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN);
    dma_stop(route);
    enum fw_status st = FW_OK;
    if (tx) {
        st = fw_wait_set(&s->SR, SPI_SR_TXE);
        if (st == FW_OK) {
            st = fw_wait_clear(&s->SR, SPI_SR_BSY);
        }
    }
    s->I2SCFGR &= ~SPI_I2SCFGR_I2SE;
    return st;
}

enum fw_status i2s_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    uint32_t route = is_tx(s) ? tx_route : rx_route;
    enum fw_status st = dma_wait(route);
    enum fw_status off = shut(s, route);
    return st != FW_OK ? st : off;
}

void i2s_dma_stop(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    (void)shut(s, is_tx(s) ? tx_route : rx_route);
}

size_t i2s_dma_remaining(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    return dma_remaining(is_tx(s) ? tx_route : rx_route) / halfwords(s);
}
