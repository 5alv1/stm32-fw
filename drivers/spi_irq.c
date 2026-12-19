/* spi_irq.c - transfers in the background, driven by the SPI interrupt
 * (spi_transfer_irq, see spi.h). Master or target; the same code for every IP
 * version, through spi_ll.h.
 *
 * Bytes go out at most two ahead of the ones received: with the one in the
 * shift register that fills the data register of the F4/F0 SPI, and it keeps
 * a target's next byte ready before the master's next clock. The transmit
 * interrupt is masked while there is nothing to send, since its flag stays set
 * (TXE, TXP) and would raise the interrupt again at once. */
#include "spi_ll.h"

/* One slot per instance chip.h lists (SPI_VECTORS). */
#define SPI_SLOT(stem) SLOT_##stem,
enum { SPI_VECTORS(SPI_SLOT) SLOT_COUNT };

struct spi_xfer {
    const uint8_t *tx;
    uint8_t *rx;
    size_t tx_left, rx_left;
    spi_done_fn done;
    volatile enum fw_status status;
    volatile bool busy;
};

static struct spi_xfer xfers[SLOT_COUNT];

static struct spi_xfer *xfer_of(SPI_TypeDef *s)
{
#define SPI_PORT(stem)             \
    if (s == stem##_REG) {         \
        return &xfers[SLOT_##stem]; \
    }
    SPI_VECTORS(SPI_PORT)
    return NULL;
}

enum fw_status spi_transfer_irq(SPI_TypeDef *s, const void *tx, void *rx, size_t len,
                                spi_done_fn done)
{
    struct spi_xfer *x = xfer_of(s);
    if (!x || len == 0u) {
        return FW_ERR_RANGE;
    }
    if (x->busy) {
        return FW_ERR_BUSY;
    }
    /* A byte left by an earlier call would answer this one. */
    for (uint32_t n = 0; n < 16u && spi_ll_rx_ready(s); n++) {
        (void)spi_ll_get(s);
    }
    x->tx = tx;
    x->rx = rx;
    x->tx_left = x->rx_left = len;
    x->done = done;
    x->status = FW_ERR_BUSY;
    x->busy = true;
    spi_ll_irq_on(s);
    spi_ll_irq_tx(s, true); /* the first bytes are loaded by the interrupt */
    return FW_OK;
}

enum fw_status spi_irq_status(SPI_TypeDef *s)
{
    struct spi_xfer *x = xfer_of(s);
    return x ? x->status : FW_ERR_RANGE;
}

void spi_irq_abort(SPI_TypeDef *s)
{
    struct spi_xfer *x = xfer_of(s);
    if (x && x->busy) {
        spi_ll_irq_off(s);
        x->busy = false;
        x->status = FW_ERR_BUS;
    }
}

static void finish(SPI_TypeDef *s, struct spi_xfer *x, enum fw_status st)
{
    spi_ll_irq_off(s);
    x->status = st;
    x->busy = false;
    if (x->done) {
        x->done(st);
    }
}

static void spi_dispatch(SPI_TypeDef *s, struct spi_xfer *x)
{
    if (!x->busy) {
        /* An interrupt that was already pending when the transfer ended or was
         * aborted. Its flags are masked now, so it cannot come again. */
        if (spi_ll_irq_is_on(s)) {
            spi_ll_irq_off(s); /* enabled, but nobody is transferring */
        }
        return;
    }
    if (spi_ll_error(s)) {
        spi_ll_clear_error(s);
        finish(s, x, FW_ERR_BUS);
        return;
    }
    /* Never more than were sent: what arrives is the answer to a byte we sent. */
    while (x->rx_left > x->tx_left && spi_ll_rx_ready(s)) {
        uint8_t b = spi_ll_get(s);
        if (x->rx) {
            *x->rx++ = b;
        }
        x->rx_left--;
    }
    while (x->tx_left != 0u && x->rx_left - x->tx_left < 2u && spi_ll_tx_ready(s)) {
        spi_ll_put(s, x->tx ? *x->tx++ : 0xFFu);
        x->tx_left--;
    }
    if (x->rx_left == 0u) {
        /* The last frame has been received. A master's SCK takes up to half a
         * bit more to go idle: BSY says when (bounded, this is an interrupt). */
        if (spi_ll_is_master(s)) {
            for (uint32_t n = 0; n < 20000u && spi_ll_busy(s); n++) {
            }
        }
        finish(s, x, FW_OK);
        return;
    }
    spi_ll_irq_tx(s, x->tx_left != 0u && x->rx_left - x->tx_left < 2u);
}

/* Weak, so an application's own SPI_<INST>_ISR replaces it; see tim.c for why
 * these beat the aliases in vectors.c. */
#define SPI_HANDLER(stem)                                   \
    void stem##_ISR(void);                                  \
    __attribute__((weak)) void stem##_ISR(void)             \
    {                                                       \
        spi_dispatch(stem##_REG, &xfers[SLOT_##stem]);      \
    }
SPI_VECTORS(SPI_HANDLER)
