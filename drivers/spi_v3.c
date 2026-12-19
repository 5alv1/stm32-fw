/* spi_v3.c - SPI with CFG1/CFG2 and packet flags (G5, H5, H7, U5). */
#include "spi_dma.h"

void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    /* Switches off with software NSS held high: SSI is set before MASTER and
     * stays set, as on a second init CFG2 already has MASTER | SSM and SSI = 0
     * would raise MODF, which blocks SPE. A MODF from earlier is cleared. */
    s->CR1 = SPI_CR1_SSI;
    s->IFCR = SPI_IFCR_MODFC;
    s->CFG1 = (7u << SPI_CFG1_DSIZE_Pos) | (div_bits << SPI_CFG1_MBR_Pos);
    /* AFCNTR: keep driving the pins while SPE is off, as it is around every
     * DMA transfer; a floating SCK can clock a selected device. */
    s->CFG2 = SPI_CFG2_MASTER | SPI_CFG2_SSM | SPI_CFG2_AFCNTR |
              ((mode & 2u) ? SPI_CFG2_CPOL : 0u) | ((mode & 1u) ? SPI_CFG2_CPHA : 0u);
    s->CR2 = 0; /* TSIZE = 0: endless transfer, one CSTART covers every call */
    s->CR1 |= SPI_CR1_SPE;
    s->CR1 |= SPI_CR1_CSTART;
}

/* Target (as HAL_SPI_SetConfig / LL_SPI_MODE_SLAVE of stm32g5xx_hal_spi.c; ST sets
 * TSIZE to the count there, 0 here is unverified): no MASTER, so no divider
 * (CFG1.MBR is not used) and no MODF. Hardware NSS is SSM = 0; software NSS selects the
 * device for good with SSM = 1, SSI = 0. TSIZE = 0 as for a controller. A
 * target that is late sends UDRDR, set to the 0xFF that an idle line reads. */
void spi_target_setup(SPI_TypeDef *s, uint32_t mode, uint32_t nss)
{
    s->CR1 = 0;
    s->IFCR = SPI_IFCR_MODFC | SPI_IFCR_OVRC | SPI_IFCR_UDRC;
    s->CFG1 = 7u << SPI_CFG1_DSIZE_Pos;
    s->CFG2 = ((nss == SPI_NSS_SOFT) ? SPI_CFG2_SSM : 0u) |
              ((mode & 2u) ? SPI_CFG2_CPOL : 0u) | ((mode & 1u) ? SPI_CFG2_CPHA : 0u);
    s->CR2 = 0;
    s->UDRDR = 0xFFu;
    s->CR1 = SPI_CR1_SPE; /* SSI = 0: selected, with software NSS */
}

/* Read out what is left in the receive FIFO (RM0514 55.4.13 step 2): a byte
 * left by a timed-out call would otherwise answer the next transfer. The FIFO
 * holds at most 16 bytes, so the loop is bounded even if SR reads stuck. */
static void drain_rx(SPI_TypeDef *s)
{
    for (uint32_t n = 0; n < 16u && (s->SR & (SPI_SR_RXP | SPI_SR_RXWNE | SPI_SR_RXPLVL)); n++) {
        (void)*(volatile uint8_t *)&s->RXDR;
    }
}

enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len)
{
    drain_rx(s);
    const uint8_t *out = tx;
    uint8_t *in = rx;
    volatile uint8_t *txdr = (volatile uint8_t *)&s->TXDR;
    volatile uint8_t *rxdr = (volatile uint8_t *)&s->RXDR;

    for (size_t i = 0; i < len; i++) {
        if (fw_wait_set(&s->SR, SPI_SR_TXP) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        *txdr = out ? out[i] : 0xFFu;
        /* The byte has been received only once the last clock is out. */
        if (fw_wait_set(&s->SR, SPI_SR_RXP) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        uint8_t b = *rxdr;
        if (in) {
            in[i] = b;
        }
    }
    return FW_OK;
}

/* CFG1 can only change while the peripheral is off. Switching off follows
 * RM0514 55.4.13: wait for TXC (TSIZE = 0, so EOT is not the flag), empty the
 * receive FIFO, then SPE = 0. With AFCNTR, MOSI changes as soon as SPE drops,
 * so dropping it with the last frame still on the bus would corrupt it. If TXC
 * never comes the peripheral is switched off anyway and the status says so. */
static enum fw_status restart(SPI_TypeDef *s, uint32_t dma_bits)
{
    /* A target has no last frame of its own to wait for: the controller ends it. */
    enum fw_status st = (s->CFG2 & SPI_CFG2_MASTER) ? fw_wait_set(&s->SR, SPI_SR_TXC) : FW_OK;
    drain_rx(s);
    s->CR1 &= ~SPI_CR1_SPE;
    s->CFG1 = (s->CFG1 & ~(SPI_CFG1_TXDMAEN | SPI_CFG1_RXDMAEN)) | dma_bits;
    return st;
}

static void go(SPI_TypeDef *s)
{
    s->CR1 |= SPI_CR1_SPE;
    if (s->CFG2 & SPI_CFG2_MASTER) { /* CSTART starts a master only */
        s->CR1 |= SPI_CR1_CSTART;
    }
}

enum fw_status spi_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, const void *tx,
                             void *rx, size_t len)
{
    (void)restart(s, SPI_CFG1_RXDMAEN); /* a stuck earlier call is not this one's error */
    enum fw_status st = spi_dma_channels(&s->TXDR, (volatile void *)(uintptr_t)&s->RXDR, tx_route, rx_route, tx, rx, len);
    if (st == FW_OK) {
        s->CFG1 |= SPI_CFG1_TXDMAEN;
    } else {
        s->CFG1 &= ~SPI_CFG1_RXDMAEN;
    }
    go(s);
    return st;
}

enum fw_status spi_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    enum fw_status st = spi_dma_complete(tx_route, rx_route);
    enum fw_status off = restart(s, 0u);
    go(s);
    return st != FW_OK ? st : off;
}
