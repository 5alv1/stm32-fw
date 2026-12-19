/* i2c_v1.c - I2C with CR1/SR1/SR2 event sequencing (F1, F2, F4, L1).
 *
 * Reading is delicate on this block: for 1 and 2 bytes, ACK/POS/STOP must be
 * set at exact points around clearing ADDR (reference manual, "master
 * receiver"), so those few steps run with interrupts masked. */
#include "dma_ll.h"
#include "i2c_async.h"

struct i2c_slot i2c_slots[I2C_SLOT_COUNT];

/* The interrupt enables of CR2 that the background code owns. */
#define IE_ALL (I2C_CR2_ITERREN | I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN)

static void i2c_reset(I2C_TypeDef *i2c)
{
    uint32_t cr2 = i2c->CR2, ccr = i2c->CCR, trise = i2c->TRISE;
    i2c->CR1 = I2C_CR1_SWRST;
    i2c->CR1 = 0;
    i2c->CR2 = cr2;
    i2c->CCR = ccr;
    i2c->TRISE = trise;
    i2c->CR1 = I2C_CR1_PE;
}

void i2c_setup(I2C_TypeDef *i2c, uint32_t timing)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (st) {
        *st = (struct i2c_slot){0};
    }
    i2c->CR1 = 0;
    i2c->CR2 = (timing & 0x3Fu) << I2C_CR2_FREQ_Pos;
    i2c->TRISE = (timing >> 8) & 0x3Fu;
    i2c->CCR = ((timing >> 16) & 0xFFFu) | ((timing & 0x80000000u) ? I2C_CCR_FS : 0u);
    i2c->CR1 = I2C_CR1_PE;
}

/* Wait for an SR1 flag, turning error flags into a status. */
static enum fw_status wait_sr1(I2C_TypeDef *i2c, uint32_t flag)
{
    enum fw_status r = fw_wait_set(&i2c->SR1, flag | I2C_SR1_AF | I2C_SR1_ARLO);
    /* BERR can be set spuriously in master mode, and the transfer goes on: it
     * is cleared and nothing else (F4 errata, "Spurious bus error detection"). */
    uint32_t sr1 = i2c->SR1;
    if (sr1 & I2C_SR1_BERR) {
        i2c->SR1 = ~I2C_SR1_BERR;
    }
    if (r != FW_OK) {
        return r;
    }
    if (sr1 & I2C_SR1_AF) {
        return FW_ERR_NACK;
    }
    return (sr1 & I2C_SR1_ARLO) ? FW_ERR_BUS : FW_OK;
}

/* START (or repeated START) and the address byte; ADDR is left set. */
static enum fw_status start(I2C_TypeDef *i2c, uint8_t addr, bool read)
{
    i2c->CR1 |= I2C_CR1_START;
    enum fw_status r = wait_sr1(i2c, I2C_SR1_SB);
    if (r != FW_OK) {
        return r;
    }
    i2c->DR = (uint8_t)((addr << 1) | (read ? 1u : 0u));
    return wait_sr1(i2c, I2C_SR1_ADDR);
}

static void clear_addr(I2C_TypeDef *i2c)
{
    (void)i2c->SR1;
    (void)i2c->SR2;
}

static enum fw_status send(I2C_TypeDef *i2c, uint8_t addr, const uint8_t *p, size_t len)
{
    enum fw_status r = start(i2c, addr, false);
    if (r != FW_OK) {
        return r;
    }
    clear_addr(i2c);
    for (size_t i = 0; i < len; i++) {
        r = wait_sr1(i2c, I2C_SR1_TXE);
        if (r != FW_OK) {
            return r;
        }
        i2c->DR = p[i];
    }
    return len ? wait_sr1(i2c, I2C_SR1_BTF) : FW_OK;
}

static enum fw_status take(I2C_TypeDef *i2c, uint32_t flag, uint8_t *dst)
{
    enum fw_status r = wait_sr1(i2c, flag);
    if (r == FW_OK) {
        *dst = (uint8_t)i2c->DR;
    }
    return r;
}

/* len >= 1. Sends STOP itself. */
static enum fw_status receive(I2C_TypeDef *i2c, uint8_t addr, uint8_t *p, size_t len)
{
    i2c->CR1 &= ~I2C_CR1_POS;
    i2c->CR1 |= I2C_CR1_ACK;
    if (len == 2u) {
        i2c->CR1 |= I2C_CR1_POS;
    }
    enum fw_status r = start(i2c, addr, true);
    if (r != FW_OK) {
        return r;
    }

    uint32_t primask = __get_PRIMASK();
    if (len == 1u) {
        i2c->CR1 &= ~I2C_CR1_ACK;
        __disable_irq();
        clear_addr(i2c);
        i2c->CR1 |= I2C_CR1_STOP;
        __set_PRIMASK(primask);
        return take(i2c, I2C_SR1_RXNE, p);
    }
    if (len == 2u) {
        __disable_irq();
        clear_addr(i2c);
        i2c->CR1 &= ~I2C_CR1_ACK;
        __set_PRIMASK(primask);
        r = wait_sr1(i2c, I2C_SR1_BTF);
        if (r != FW_OK) {
            return r;
        }
        __disable_irq();
        i2c->CR1 |= I2C_CR1_STOP;
        p[0] = (uint8_t)i2c->DR;
        __set_PRIMASK(primask);
        p[1] = (uint8_t)i2c->DR;
        return FW_OK;
    }

    clear_addr(i2c);
    while (len > 3u) {
        r = take(i2c, I2C_SR1_RXNE, p);
        if (r != FW_OK) {
            return r;
        }
        p++;
        len--;
    }
    r = wait_sr1(i2c, I2C_SR1_BTF); /* byte N-2 in DR, N-1 in the shifter */
    if (r != FW_OK) {
        return r;
    }
    i2c->CR1 &= ~I2C_CR1_ACK;
    __disable_irq();
    p[0] = (uint8_t)i2c->DR;
    i2c->CR1 |= I2C_CR1_STOP;
    p[1] = (uint8_t)i2c->DR;
    __set_PRIMASK(primask);
    return take(i2c, I2C_SR1_RXNE, &p[2]);
}

static enum fw_status finish(I2C_TypeDef *i2c, enum fw_status r)
{
    if (r == FW_ERR_NACK) {
        i2c->CR1 |= I2C_CR1_STOP;
        i2c->SR1 = ~I2C_SR1_AF;
    } else if (r != FW_OK) {
        i2c_reset(i2c);
    }
    return r;
}

static enum fw_status transfer_polled(I2C_TypeDef *i2c, uint8_t addr, const uint8_t *tx,
                                      size_t tx_len, uint8_t *rx, size_t rx_len)
{
    if (fw_wait_clear(&i2c->SR2, I2C_SR2_BUSY) != FW_OK) {
        i2c_reset(i2c);
        return FW_ERR_TIMEOUT;
    }
    if (tx_len || !rx_len) { /* a zero-length write probes the address */
        enum fw_status r = send(i2c, addr, tx, tx_len);
        if (r != FW_OK) {
            return finish(i2c, r);
        }
        if (!rx_len) {
            i2c->CR1 |= I2C_CR1_STOP;
            return FW_OK;
        }
    }
    return finish(i2c, receive(i2c, addr, rx, rx_len));
}

/* As in i2c_v2.c: the blocking calls poll the flags, so the interrupts are off
 * while they run, and they refuse to run over a transfer in the background. */
static enum fw_status transfer(I2C_TypeDef *i2c, uint8_t addr, const uint8_t *tx, size_t tx_len,
                               uint8_t *rx, size_t rx_len)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (!st) {
        return transfer_polled(i2c, addr, tx, tx_len, rx, rx_len);
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool busy = st->phase != PH_IDLE || st->tphase != PH_IDLE;
    uint32_t ie = i2c->CR2 & IE_ALL;
    if (!busy) {
        i2c->CR2 &= ~IE_ALL;
    }
    __set_PRIMASK(primask);
    if (busy) {
        return FW_ERR_BUSY;
    }
    enum fw_status r = transfer_polled(i2c, addr, tx, tx_len, rx, rx_len);
    i2c->CR2 |= ie;
    return r;
}

enum fw_status i2c_write(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len)
{
    return transfer(i2c, addr, data, len, NULL, 0);
}

enum fw_status i2c_read(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len)
{
    return len ? transfer(i2c, addr, NULL, 0, data, len) : FW_OK;
}

enum fw_status i2c_write_read(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                              void *rx, size_t rx_len)
{
    return transfer(i2c, addr, tx, tx_len, rx, rx_len);
}

/* ---- Transfers in the background -------------------------------------------
 * The event sequences are those of ST's HAL (stm32f4xx_hal_i2c.c:
 * HAL_I2C_EV_IRQHandler, I2C_Master_ADDR, I2C_MasterReceive_RXNE/_BTF,
 * I2C_MasterTransmit_TXE/_BTF, I2C_DMAXferCplt, I2C_Slave_*), without its
 * sequential-frame options. The 1-, 2- and 3-byte read endings are the
 * ones of receive() above. With DMA, the DMA interrupt (not the I2C one) ends
 * the data phase, as in the HAL. */

/* The CR2 interrupt enables that match the state of the slot. */
static void apply_irqs(I2C_TypeDef *i2c, const struct i2c_slot *st)
{
    uint32_t ie = 0;
    if (st->phase != PH_IDLE) {
        bool dma = (st->phase == PH_READ ? st->rx_route : st->tx_route) != 0u;
        ie |= I2C_CR2_ITERREN;
        /* A DMA phase has no data interrupts: its RX end comes from the DMA
         * interrupt, and so does the start of the TX end (BTF). The event
         * interrupt is on for SB and ADDR (step 0) and for that BTF (step 2). */
        if (!dma || st->step != 1u) {
            ie |= I2C_CR2_ITEVTEN;
        }
        if (!dma) {
            ie |= I2C_CR2_ITBUFEN;
        }
    }
    if (st->tgt) {
        ie |= I2C_CR2_ITERREN | I2C_CR2_ITEVTEN;
        if (st->tphase != PH_IDLE) {
            ie |= I2C_CR2_ITBUFEN;
        }
    }
    i2c->CR2 = (i2c->CR2 & ~IE_ALL) | ie;
}

static void clear_addr_flag(I2C_TypeDef *i2c)
{
    (void)i2c->SR1;
    (void)i2c->SR2;
}

static void dma_off(I2C_TypeDef *i2c, struct i2c_slot *st)
{
    i2c->CR2 &= ~(I2C_CR2_DMAEN | I2C_CR2_LAST);
    if (st->tx_route) {
        (dma_on_event)(st->tx_route, 0u, NULL);
        dma_stop(st->tx_route);
    }
    if (st->rx_route) {
        (dma_on_event)(st->rx_route, 0u, NULL);
        dma_stop(st->rx_route);
    }
}

static void master_end(I2C_TypeDef *i2c, struct i2c_slot *st, enum fw_status r, bool reset)
{
    i2c_done_fn done = st->done;
    size_t moved = st->moved;

    dma_off(i2c, st);
    st->phase = PH_IDLE;
    if (reset) {
        i2c_reset(i2c);
    } else if (r == FW_OK) {
        /* Let the STOP finish, so that `done` may start the next transfer: at
         * most a couple of SCL periods at the slowest speed. */
        for (uint32_t n = 50u * (HCLK_HZ / 1000000u); n && (i2c->CR1 & I2C_CR1_STOP); n--) {
        }
    }
    i2c->CR1 &= ~I2C_CR1_POS;
    if (st->tgt) {
        i2c->CR1 |= I2C_CR1_ACK;
    }
    apply_irqs(i2c, st);
    st->done = NULL;
    st->result = r;
    if (done) {
        done(i2c, r, moved);
    }
}

static void dma_event(I2C_TypeDef *i2c, struct i2c_slot *st, uint32_t ev);
#define I2C_DMA_FN(stem)                                         \
    static void stem##_dma(uint32_t ev)                          \
    {                                                            \
        dma_event(stem##_REG, &i2c_slots[SLOT_##stem], ev);      \
    }
I2C_VECTORS(I2C_DMA_FN)
#define I2C_DMA_REF(stem) stem##_dma,
static const dma_fn i2c_dma_fns[] = {I2C_VECTORS(I2C_DMA_REF)};

/* START for a phase (also the repeated START). */
static enum fw_status phase_begin(I2C_TypeDef *i2c, struct i2c_slot *st, enum i2c_phase ph)
{
    bool read = ph == PH_READ;
    uint32_t route = read ? st->rx_route : st->tx_route;
    size_t len = read ? st->rx_len : st->tx_len;
    struct i2c_slot *base = i2c_slots;

    st->phase = ph;
    st->pos = 0;
    st->step = 0;
    if (route) {
        /* The slot's DMA handler is set before the transfer starts (dma.h). */
        (dma_on_event)(route, st->prio, i2c_dma_fns[st - base]);
        enum fw_status r = dma_start(route, &i2c->DR,
                                     read ? (const void *)st->rx : (const void *)st->tx, len,
                                     (read ? DMA_FROM_PERIPH : DMA_TO_PERIPH) | DMA_MEM_INC);
        if (r != FW_OK) {
            return r;
        }
        dma_request_owner(route, &i2c->CR2, I2C_CR2_DMAEN);
        i2c->CR2 |= I2C_CR2_DMAEN;
    }
    if (read) {
        i2c->CR1 &= ~I2C_CR1_POS;
        i2c->CR1 |= I2C_CR1_ACK;
    }
    apply_irqs(i2c, st);
    i2c->CR1 |= I2C_CR1_START;
    return FW_OK;
}

/* DMA interrupt: the data phase of a transfer by DMA is over (or failed). */
static void dma_event(I2C_TypeDef *i2c, struct i2c_slot *st, uint32_t ev)
{
    if (st->phase == PH_IDLE) {
        return;
    }
    if (ev & DMA_EV_ERROR) {
        master_end(i2c, st, FW_ERR_BUS, true);
    } else if (ev & DMA_EV_DONE) {
        if (st->phase == PH_WRITE) {
            st->moved += st->tx_len;
            i2c->CR2 &= ~I2C_CR2_DMAEN;
            st->step = 2; /* BTF ends the write */
            apply_irqs(i2c, st);
        } else {
            st->moved += st->rx_len;
            i2c->CR2 &= ~(I2C_CR2_DMAEN | I2C_CR2_LAST);
            i2c->CR1 |= I2C_CR1_STOP; /* I2C_DMAXferCplt */
            master_end(i2c, st, FW_OK, false);
        }
    } else {
        return;
    }
}

/* The write is all out (BTF): STOP, or START again for the read. */
static void write_done(I2C_TypeDef *i2c, struct i2c_slot *st)
{
    if (st->rx_len) {
        enum fw_status r = phase_begin(i2c, st, PH_READ);
        if (r != FW_OK) {
            i2c->CR1 |= I2C_CR1_STOP;
            master_end(i2c, st, r, false);
        }
    } else {
        i2c->CR1 |= I2C_CR1_STOP;
        master_end(i2c, st, FW_OK, false);
    }
}

static void take_byte(I2C_TypeDef *i2c, struct i2c_slot *st)
{
    st->rx[st->pos++] = (uint8_t)i2c->DR;
    st->moved++;
}

static void master_irq(I2C_TypeDef *i2c, struct i2c_slot *st, uint32_t sr1)
{
    bool read = st->phase == PH_READ;
    bool dma = (read ? st->rx_route : st->tx_route) != 0u;
    size_t rem = st->rx_len - st->pos;

    /* BERR is spurious in master mode (errata, see wait_sr1): cleared. */
    if (sr1 & I2C_SR1_BERR) {
        i2c->SR1 = ~I2C_SR1_BERR;
    }
    if (sr1 & I2C_SR1_ARLO) {
        i2c->SR1 = ~I2C_SR1_ARLO;
        master_end(i2c, st, FW_ERR_BUS, true);
        return;
    }
    if (sr1 & I2C_SR1_AF) {
        i2c->SR1 = ~I2C_SR1_AF;
        i2c->CR1 |= I2C_CR1_STOP;
        master_end(i2c, st, FW_ERR_NACK, false);
        return;
    }
    if (sr1 & I2C_SR1_SB) {
        i2c->DR = (uint8_t)((st->addr << 1) | (read ? 1u : 0u)); /* reading SR1 above, now DR */
    } else if (sr1 & I2C_SR1_ADDR) {
        if (!read) {
            clear_addr_flag(i2c);
        } else if (dma) {
            if (rem == 1u) {
                i2c->CR1 &= ~I2C_CR1_ACK;
            } else if (rem == 2u) {
                i2c->CR1 &= ~I2C_CR1_ACK;
                i2c->CR1 |= I2C_CR1_POS;
                i2c->CR2 |= I2C_CR2_LAST;
            } else {
                i2c->CR2 |= I2C_CR2_LAST;
            }
            clear_addr_flag(i2c);
        } else if (rem == 1u) {
            /* The NACK and STOP of a 1-byte read must follow ADDR at once. */
            i2c->CR1 &= ~I2C_CR1_ACK;
            clear_addr_flag(i2c);
            i2c->CR1 |= I2C_CR1_STOP;
        } else {
            if (rem == 2u) {
                i2c->CR1 &= ~I2C_CR1_ACK;
                i2c->CR1 |= I2C_CR1_POS;
            }
            clear_addr_flag(i2c);
        }
        if (dma) {
            st->step = 1; /* the DMA interrupt takes over */
            apply_irqs(i2c, st);
        }
    } else if (!read) {
        if (dma) {
            if ((sr1 & I2C_SR1_BTF) && st->step == 2u) {
                write_done(i2c, st);
            }
        } else if ((sr1 & I2C_SR1_TXE) && !(sr1 & I2C_SR1_BTF)) {
            if (st->pos < st->tx_len) {
                i2c->DR = st->tx[st->pos++];
                st->moved++;
            }
            if (st->pos >= st->tx_len) {
                i2c->CR2 &= ~I2C_CR2_ITBUFEN; /* BTF will tell */
            }
        } else if (sr1 & I2C_SR1_BTF) {
            if (st->pos < st->tx_len) {
                i2c->DR = st->tx[st->pos++];
                st->moved++;
            } else {
                write_done(i2c, st);
            }
        }
    } else if (!dma) {
        if ((sr1 & I2C_SR1_RXNE) && !(sr1 & I2C_SR1_BTF)) {
            if (rem > 3u) {
                take_byte(i2c, st);
                if (rem - 1u == 3u) {
                    i2c->CR2 &= ~I2C_CR2_ITBUFEN; /* the last 3 go by BTF */
                }
            } else if (rem <= 1u) {
                take_byte(i2c, st);
                master_end(i2c, st, FW_OK, false);
            } else {
                i2c->CR2 &= ~I2C_CR2_ITBUFEN;
            }
        } else if (sr1 & I2C_SR1_BTF) {
            if (rem == 4u) {
                i2c->CR2 &= ~I2C_CR2_ITBUFEN;
                take_byte(i2c, st);
            } else if (rem == 3u) {
                i2c->CR2 &= ~I2C_CR2_ITBUFEN;
                i2c->CR1 &= ~I2C_CR1_ACK;
                take_byte(i2c, st);
            } else if (rem == 2u) {
                i2c->CR1 |= I2C_CR1_STOP;
                take_byte(i2c, st);
                take_byte(i2c, st);
                master_end(i2c, st, FW_OK, false);
            } else {
                take_byte(i2c, st);
            }
        }
    }
}

/* ---- Target mode (HAL I2C_Slave_ADDR, _STOPF, _AF, _SlaveTransmit_TXE ...) */

static void target_phase_end(struct i2c_slot *st, I2C_TypeDef *i2c)
{
    if (st->tphase == PH_IDLE) {
        return;
    }
    enum i2c_phase ph = st->tphase;
    size_t n = st->tn;
    st->tphase = PH_IDLE;
    st->tgt(i2c, ph == PH_READ ? I2C_TARGET_READ_DONE : I2C_TARGET_WRITE_DONE, n);
}

static void target_irq(I2C_TypeDef *i2c, struct i2c_slot *st, uint32_t sr1)
{
    if (sr1 & I2C_SR1_BERR) {
        i2c->SR1 = ~I2C_SR1_BERR;
    }
    if (sr1 & I2C_SR1_ARLO) {
        i2c->SR1 = ~I2C_SR1_ARLO;
    }
    if (sr1 & I2C_SR1_OVR) {
        i2c->SR1 = ~I2C_SR1_OVR; /* a byte was lost: counted */
        st->lost++;
    }
    if (sr1 & I2C_SR1_ADDR) {
        uint32_t sr2 = i2c->SR2; /* this read clears ADDR, after SR1 */
        target_phase_end(st, i2c);
        bool read = (sr2 & I2C_SR2_TRA) != 0u;
        st->tphase = read ? PH_READ : PH_WRITE;
        st->tn = 0;
        st->trx = NULL;
        st->trx_len = 0;
        st->ttx = NULL;
        st->ttx_len = 0;
        i2c->CR1 |= I2C_CR1_ACK;
        apply_irqs(i2c, st);
        st->tgt(i2c, read ? I2C_TARGET_READ_REQ : I2C_TARGET_WRITE_REQ, 0u);
        return;
    }
    if (sr1 & I2C_SR1_STOPF) {
        (void)i2c->SR1; /* cleared by reading SR1, then writing CR1 */
        i2c->CR1 |= I2C_CR1_ACK;
        target_phase_end(st, i2c);
        apply_irqs(i2c, st);
        return;
    }
    if (sr1 & I2C_SR1_AF) {
        i2c->SR1 = ~I2C_SR1_AF; /* the master NACKs its last byte */
    }
    if (st->tphase == PH_READ && (sr1 & (I2C_SR1_TXE | I2C_SR1_BTF))) {
        if (st->tn < st->ttx_len) {
            i2c->DR = st->ttx[st->tn++];
        } else {
            i2c->DR = 0xFFu;
            st->lost++;
        }
    } else if (st->tphase == PH_WRITE && (sr1 & (I2C_SR1_RXNE | I2C_SR1_BTF))) {
        uint8_t b = (uint8_t)i2c->DR;
        if (st->tn < st->trx_len) {
            st->trx[st->tn++] = b;
        } else {
            st->lost++;
        }
        if (st->tn >= st->trx_len) {
            i2c->CR1 &= ~I2C_CR1_ACK; /* no room for the next one */
        }
    }
}

static void i2c_dispatch(I2C_TypeDef *i2c, struct i2c_slot *st)
{
    uint32_t sr1 = i2c->SR1;
    if (st->phase != PH_IDLE) {
        master_irq(i2c, st, sr1);
    } else if (st->tgt) {
        target_irq(i2c, st, sr1);
    } else {
        i2c->CR2 &= ~IE_ALL; /* nothing waits for it: switch it off rather than loop */
    }
}

/* Weak, so an application's own I2C_<INST>_ISR / _ER_ISR replaces them. */
#define I2C_HANDLER(stem)                                       \
    void stem##_ISR(void);                                      \
    __attribute__((weak)) void stem##_ISR(void)                 \
    {                                                           \
        i2c_dispatch(stem##_REG, &i2c_slots[SLOT_##stem]);      \
    }                                                           \
    void stem##_ER_ISR(void);                                   \
    __attribute__((weak)) void stem##_ER_ISR(void)              \
    {                                                           \
        i2c_dispatch(stem##_REG, &i2c_slots[SLOT_##stem]);      \
    }
I2C_VECTORS(I2C_HANDLER)

enum fw_status i2c_xfer(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len, void *rx,
                        size_t rx_len, uint32_t tx_route, uint32_t rx_route, i2c_done_fn done)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (!st) {
        return FW_ERR_RANGE;
    }
    if ((tx_route && tx_len > 0xFFFFu) || (rx_route && rx_len > 0xFFFFu)) {
        return FW_ERR_RANGE;
    }
    /* Claim the controller with interrupts masked, but start the DMA with them
     * on: stopping a channel waits on millis(), which stands still while masked. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (st->phase != PH_IDLE || st->tphase != PH_IDLE || (i2c->SR2 & I2C_SR2_BUSY)) {
        __set_PRIMASK(primask);
        return FW_ERR_BUSY;
    }
    st->phase = PH_WRITE; /* claimed; nothing happens before the START in phase_begin() */
    __set_PRIMASK(primask);
    st->done = done;
    st->tx = tx;
    st->rx = rx;
    st->tx_len = tx_len;
    st->rx_len = rx_len;
    st->tx_route = tx_len ? tx_route : 0u;
    st->rx_route = rx_len ? rx_route : 0u;
    st->addr = addr;
    st->err = FW_OK;
    st->moved = 0;
    st->result = FW_OK;
    /* A zero-length write is an address probe: START, address, STOP. */
    enum fw_status r = phase_begin(i2c, st, tx_len || !rx_len ? PH_WRITE : PH_READ);
    if (r != FW_OK) {
        dma_off(i2c, st);
        st->phase = PH_IDLE;
        apply_irqs(i2c, st);
        st->done = NULL;
    }
    return r;
}

void i2c_abort(I2C_TypeDef *i2c)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (!st) {
        return;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool running = st->phase != PH_IDLE;
    st->phase = PH_IDLE;
    st->done = NULL;
    st->result = FW_ERR_TIMEOUT;
    __set_PRIMASK(primask);
    if (running) { /* with interrupts on again: stopping DMA waits on millis() */
        dma_off(i2c, st);
        i2c_reset(i2c);
        apply_irqs(i2c, st);
    }
}

void i2c_target_start(I2C_TypeDef *i2c, uint8_t addr, i2c_target_fn handler)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (!st || !handler) {
        return;
    }
    /* RM0368: bit 14 of OAR1 must be kept at 1; ADDMODE 0 is 7-bit. */
    i2c->OAR1 = (1u << 14) | ((uint32_t)addr << 1);
    st->tphase = PH_IDLE;
    st->lost = 0;
    st->tgt = handler;
    i2c->CR1 |= I2C_CR1_ACK;
    apply_irqs(i2c, st);
}

void i2c_target_stop(I2C_TypeDef *i2c)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (!st) {
        return;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    st->tgt = NULL;
    st->tphase = PH_IDLE;
    i2c->OAR1 = 1u << 14;
    i2c->CR1 &= ~I2C_CR1_ACK;
    apply_irqs(i2c, st);
    __set_PRIMASK(primask);
}

#include "i2c_common.inc"
