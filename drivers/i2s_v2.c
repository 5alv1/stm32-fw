/* i2s_v2.c - I2S on the SPI with CFG1/CFG2 and a FIFO (G5, H5, H7, U5).
 * Compared with ST's stm32g5xx_hal_i2s.c (HAL2) and stm32g5xx_ll_spi.h:
 * HAL_I2S_MASTER_SetConfig (ConfigBus, prescaler, then I2SMOD), the prescaler
 * rounding of I2S_SetAudioFrequency (also i2s.h), HAL_I2S_*_DMA (DMA request
 * bits, SPE, then CSTART for a master only). Not compared line by line: the
 * stop sequence (HAL_I2S_Abort). */
#include "i2s.h"

void i2s_setup(SPI_TypeDef *s, uint32_t mode, uint32_t standard, uint32_t format, uint32_t div,
               uint32_t odd)
{
    if (!(mode & 2u)) {
        div = 2u; /* a target has no divider */
        odd = 0u;
    }
    /* LL_I2S_DATA_FORMAT_*: the channel length bit is only for 16 bits in 32. */
    uint32_t fmt = format == I2S_16_EXT ? SPI_I2SCFGR_CHLEN
                   : format == I2S_24   ? SPI_I2SCFGR_DATLEN_0
                   : format == I2S_32   ? SPI_I2SCFGR_DATLEN_1
                                        : 0u;
    s->CR1 = 0; /* SPE = 0: the configuration registers are writable */
    s->IFCR = SPI_IFCR_OVRC | SPI_IFCR_UDRC | SPI_IFCR_MODFC;
    s->CFG1 = 0; /* FTHLV = 1 data, no DMA requests */
    /* A master keeps driving CK and WS while SPE is off, as spi_v3.c does. */
    s->CFG2 = (mode & 2u) ? SPI_CFG2_AFCNTR : 0u;
    s->CR2 = 0; /* TSIZE = 0: endless */
    s->I2SCFGR = ((mode & I2S_MODE_MASK) << SPI_I2SCFGR_I2SCFG_Pos) |
                 (standard << SPI_I2SCFGR_I2SSTD_Pos) | fmt |
                 ((mode & I2S_CK_HIGH) ? SPI_I2SCFGR_CKPOL : 0u) |
                 (div << SPI_I2SCFGR_I2SDIV_Pos) | (odd << SPI_I2SCFGR_ODD_Pos) |
                 ((mode & I2S_MCLK_OUT) ? SPI_I2SCFGR_MCKOE : 0u);
    s->I2SCFGR |= SPI_I2SCFGR_I2SMOD;
}

static bool is_tx(SPI_TypeDef *s)
{
    return !((s->I2SCFGR >> SPI_I2SCFGR_I2SCFG_Pos) & 1u);
}

static bool is_master(SPI_TypeDef *s)
{
    return ((s->I2SCFGR >> SPI_I2SCFGR_I2SCFG_Pos) & 2u) != 0u;
}

static bool wide(SPI_TypeDef *s)
{
    return (s->I2SCFGR & SPI_I2SCFGR_DATLEN) != 0u; /* 24 or 32 bits: 32-bit access */
}

enum fw_status i2s_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, void *buf,
                             size_t nsamples, uint32_t flags)
{
    bool tx = is_tx(s);
    if (nsamples == 0u || nsamples > 0xFFFFu) {
        return FW_ERR_RANGE;
    }
    s->IFCR = SPI_IFCR_OVRC | SPI_IFCR_UDRC;
    enum fw_status st =
        dma_start(tx ? tx_route : rx_route, tx ? (volatile void *)&s->TXDR : (volatile void *)(uintptr_t)&s->RXDR,
                  buf, nsamples,
                  (tx ? DMA_TO_PERIPH : DMA_FROM_PERIPH) | DMA_MEM_INC |
                      (wide(s) ? DMA_32BIT : DMA_16BIT) | (flags & DMA_CIRCULAR));
    if (st == FW_OK) {
        s->CFG1 |= tx ? SPI_CFG1_TXDMAEN : SPI_CFG1_RXDMAEN;
        s->CR1 |= SPI_CR1_SPE;
        if (is_master(s)) {
            s->CR1 |= SPI_CR1_CSTART;
        }
    }
    return st;
}

/* A master is suspended at the end of the frame (CSUSP, wait SUSP) before SPE
 * drops, as HAL_I2S_MASTER_Pause does; after a transmission its FIFO is empty
 * first (TXC). A target just switches off. The DMA channel is stopped first. */
static enum fw_status shut(SPI_TypeDef *s, uint32_t route)
{
    enum fw_status st = FW_OK;
    s->CFG1 &= ~(SPI_CFG1_TXDMAEN | SPI_CFG1_RXDMAEN);
    dma_stop(route);
    if (is_master(s)) {
        if (is_tx(s)) {
            st = fw_wait_set(&s->SR, SPI_SR_TXC);
        }
        s->CR1 |= SPI_CR1_CSUSP;
        enum fw_status susp = fw_wait_set(&s->SR, SPI_SR_SUSP);
        st = st != FW_OK ? st : susp;
        s->IFCR = SPI_IFCR_SUSPC;
    }
    s->CR1 &= ~SPI_CR1_SPE;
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
    return dma_remaining(is_tx(s) ? tx_route : rx_route);
}
