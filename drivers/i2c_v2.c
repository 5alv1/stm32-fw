/* i2c_v2.c - I2C with TIMINGR and automatic sequencing (F0, G0, G5, L4, L5). */
#include "dma_ll.h"
#include "i2c_async.h"

#define CHUNK_MAX 255u /* CR2.NBYTES is 8 bits; longer transfers use RELOAD */

struct i2c_slot i2c_slots[I2C_SLOT_COUNT];

/* Every interrupt enable of CR1 that the background code owns. */
#define IE_ALL (I2C_CR1_ERRIE | I2C_CR1_TCIE | I2C_CR1_STOPIE | I2C_CR1_NACKIE | \
                I2C_CR1_ADDRIE | I2C_CR1_RXIE | I2C_CR1_TXIE)
#define DMA_ALL (I2C_CR1_TXDMAEN | I2C_CR1_RXDMAEN)

void i2c_setup(I2C_TypeDef *i2c, uint32_t timing)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    i2c->CR1 = 0;
    i2c->TIMINGR = timing;
    if (st) {
        *st = (struct i2c_slot){0};
    }
    i2c->CR1 = I2C_CR1_PE;
}

/* Clearing PE resets the state machine and releases the lines. */
static void i2c_reset(I2C_TypeDef *i2c)
{
    i2c->CR1 &= ~I2C_CR1_PE;
    while (i2c->CR1 & I2C_CR1_PE) {
    }
    i2c->CR1 |= I2C_CR1_PE;
}

/* Wait for an ISR flag, turning NACK and bus errors into a status. */
static enum fw_status wait_isr(I2C_TypeDef *i2c, uint32_t flag)
{
    enum fw_status r = fw_wait_set(&i2c->ISR, flag | I2C_ISR_NACKF | I2C_ISR_ARLO);
    /* BERR can be set spuriously in master mode, and the transfer goes on: it
     * is cleared and nothing else (ES0219 2.8.6, ES0448 2.13.2, ES0656 2.13.2). */
    if (i2c->ISR & I2C_ISR_BERR) {
        i2c->ICR = I2C_ICR_BERRCF;
    }
    if (r == FW_OK) {
        if (i2c->ISR & I2C_ISR_NACKF) {
            r = FW_ERR_NACK;
        } else if (i2c->ISR & I2C_ISR_ARLO) {
            r = FW_ERR_BUS;
        }
    }
    if (r == FW_ERR_NACK) {
        /* The block sends STOP by itself after a NACK. */
        (void)fw_wait_set(&i2c->ISR, I2C_ISR_STOPF);
        i2c->ICR = I2C_ICR_NACKCF | I2C_ICR_STOPCF;
        i2c->ISR = I2C_ISR_TXE; /* flush a byte left in TXDR */
    } else if (r != FW_OK) {
        i2c_reset(i2c);
    }
    return r;
}

static uint32_t nbytes_bits(size_t left)
{
    return left > CHUNK_MAX ? (CHUNK_MAX << I2C_CR2_NBYTES_Pos) | I2C_CR2_RELOAD
                            : (uint32_t)left << I2C_CR2_NBYTES_Pos;
}

/* One START .. TC phase; no STOP, so a repeated START can follow. */
static enum fw_status phase(I2C_TypeDef *i2c, uint8_t addr, uint8_t *p, size_t len, bool read)
{
    uint32_t cr2 = ((uint32_t)addr << 1) | (read ? I2C_CR2_RD_WRN : 0u);
    uint32_t chunk = len > CHUNK_MAX ? CHUNK_MAX : (uint32_t)len;
    enum fw_status r;

    i2c->CR2 = cr2 | nbytes_bits(len) | I2C_CR2_START;
    while (len) {
        if (read && chunk == 1u && len > 1u) {
            /* ES0219 2.8.7: if byte N-1 was read after TCR came up, byte N
             * stays in the shift register until NBYTES is reloaded, so RXNE
             * would never come. Reload first; byte N belongs to the old count.
             * Not covered: N-1 read in the four APB clocks before TCR loses
             * byte N for good (the read then ends in FW_ERR_TIMEOUT). */
            r = wait_isr(i2c, I2C_ISR_RXNE | I2C_ISR_TCR);
            if (r != FW_OK) {
                return r;
            }
            uint32_t isr = i2c->ISR;
            if ((isr & I2C_ISR_TCR) && !(isr & I2C_ISR_RXNE)) {
                size_t rest = len - 1u;
                i2c->CR2 = cr2 | nbytes_bits(rest);
                chunk = 1u + (rest > CHUNK_MAX ? CHUNK_MAX : (uint32_t)rest);
            }
        }
        r = wait_isr(i2c, read ? I2C_ISR_RXNE : I2C_ISR_TXIS);
        if (r != FW_OK) {
            return r;
        }
        if (read) {
            *p++ = (uint8_t)i2c->RXDR;
        } else {
            i2c->TXDR = *p++;
        }
        len--;
        if (--chunk == 0u && len) {
            r = wait_isr(i2c, I2C_ISR_TCR);
            if (r != FW_OK) {
                return r;
            }
            chunk = len > CHUNK_MAX ? CHUNK_MAX : (uint32_t)len;
            i2c->CR2 = cr2 | nbytes_bits(len); /* writing NBYTES resumes */
        }
    }
    return wait_isr(i2c, I2C_ISR_TC);
}

static enum fw_status transfer_polled(I2C_TypeDef *i2c, uint8_t addr, const uint8_t *tx,
                                      size_t tx_len, uint8_t *rx, size_t rx_len)
{
    enum fw_status r = FW_OK;

    if (fw_wait_clear(&i2c->ISR, I2C_ISR_BUSY) != FW_OK) {
        i2c_reset(i2c);
        return FW_ERR_TIMEOUT;
    }
    if (!tx_len && !rx_len) {
        /* Address probe, as ST's HAL_I2C_IsDeviceReady does it: NBYTES = 0 with
         * AUTOEND, so the block sends the STOP itself, after the ACK as after
         * a NACK. STOPF then ends the wait; no TC is raised for NBYTES = 0. */
        i2c->CR2 = ((uint32_t)addr << 1) | I2C_CR2_AUTOEND | I2C_CR2_START;
        r = wait_isr(i2c, I2C_ISR_STOPF);
        if (r == FW_OK) { /* after a NACK wait_isr has cleared both */
            i2c->ICR = I2C_ICR_STOPCF;
        }
        return r;
    }
    if (tx_len) {
        r = phase(i2c, addr, (uint8_t *)(uintptr_t)tx, tx_len, false);
    }
    if (r == FW_OK && rx_len) {
        r = phase(i2c, addr, rx, rx_len, true);
    }
    if (r != FW_OK) {
        return r;
    }
    i2c->CR2 |= I2C_CR2_STOP;
    r = wait_isr(i2c, I2C_ISR_STOPF);
    i2c->ICR = I2C_ICR_STOPCF;
    return r;
}

/* The blocking calls poll the flags: with a transfer in the background they
 * would fight over them, and the target's interrupts would take the data
 * flags of this transfer, so those are off while it runs. */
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
    uint32_t ie = i2c->CR1 & IE_ALL;
    if (!busy) {
        i2c->CR1 &= ~IE_ALL;
    }
    __set_PRIMASK(primask);
    if (busy) {
        return FW_ERR_BUSY;
    }
    enum fw_status r = transfer_polled(i2c, addr, tx, tx_len, rx, rx_len);
    i2c->CR1 |= ie;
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

/* ---- Transfers in the background ------------------------------------------
 * The sequence follows ST's HAL (stm32l5xx_hal_i2c.c: I2C_Master_ISR_IT and
 * _DMA, I2C_ITMasterCplt): every chunk is programmed into NBYTES, the last of
 * the transfer with AUTOEND so that the block sends the STOP itself, and the
 * transfer ends on STOPF. A NACK also ends in STOPF (the block sends the STOP
 * after it). The write of a write-read ends in TC, which starts the read. */

/* RM0091 / HAL: the interrupt enables that match the state of the slot. */
static void apply_irqs(I2C_TypeDef *i2c, const struct i2c_slot *st)
{
    uint32_t ie = 0;
    if (st->phase != PH_IDLE) {
        ie |= I2C_CR1_ERRIE | I2C_CR1_TCIE | I2C_CR1_STOPIE | I2C_CR1_NACKIE;
        if (st->phase == PH_WRITE && !st->tx_route) {
            ie |= I2C_CR1_TXIE;
        }
        if (st->phase == PH_READ && !st->rx_route) {
            ie |= I2C_CR1_RXIE;
        }
    }
    if (st->tgt) {
        ie |= I2C_CR1_ERRIE | I2C_CR1_STOPIE | I2C_CR1_NACKIE | I2C_CR1_ADDRIE |
              I2C_CR1_RXIE | I2C_CR1_TXIE;
    }
    i2c->CR1 = (i2c->CR1 & ~IE_ALL) | ie;
}

/* HAL I2C_Flush_TXDR: a byte left in TXDR (after a NACK, or at the end of a
 * target read) must not go out with the next transfer. */
static void flush_txdr(I2C_TypeDef *i2c)
{
    if (i2c->ISR & I2C_ISR_TXIS) {
        i2c->TXDR = 0u;
    }
    if (!(i2c->ISR & I2C_ISR_TXE)) {
        i2c->ISR = I2C_ISR_TXE;
    }
}

/* Gives the next chunk of the phase to NBYTES. */
static void program(I2C_TypeDef *i2c, struct i2c_slot *st, bool start)
{
    bool read = st->phase == PH_READ;
    uint32_t n = st->left > CHUNK_MAX ? CHUNK_MAX : (uint32_t)st->left;
    bool reload = st->left > CHUNK_MAX;
#ifdef CHIP_I2C_RX_RELOAD_BYTE
    /* ES0219 2.8.7 (F030): ST's HAL (stm32f0xx_hal_i2c.c, "Errata workaround
     * 170323") reloads a read one byte at a time while more than 255 remain
     * after the first chunk, so that byte N-1 is never read after TCR. */
    if (reload && read && !start) {
        n = 1u;
    }
#endif
    st->left -= n;
    i2c->CR2 = ((uint32_t)st->addr << 1) | (read ? I2C_CR2_RD_WRN : 0u) |
               (n << I2C_CR2_NBYTES_Pos) |
               (reload ? I2C_CR2_RELOAD : (st->final ? I2C_CR2_AUTOEND : 0u)) |
               (start ? I2C_CR2_START : 0u);
}

/* START of a phase (also the repeated START). */
static enum fw_status phase_begin(I2C_TypeDef *i2c, struct i2c_slot *st, enum i2c_phase ph)
{
    bool read = ph == PH_READ;
    uint32_t route = read ? st->rx_route : st->tx_route;
    size_t len = read ? st->rx_len : st->tx_len;

    st->phase = ph;
    st->pos = 0;
    st->left = len;
    st->final = read || !st->rx_len;
    if (route) {
        enum fw_status r = dma_start(route, read ? (volatile void *)&i2c->RXDR : (volatile void *)&i2c->TXDR,
                                     read ? (const void *)st->rx : (const void *)st->tx, len,
                                     (read ? DMA_FROM_PERIPH : DMA_TO_PERIPH) | DMA_MEM_INC);
        if (r != FW_OK) {
            return r;
        }
        uint32_t bit = read ? I2C_CR1_RXDMAEN : I2C_CR1_TXDMAEN;
        dma_request_owner(route, &i2c->CR1, bit);
        i2c->CR1 |= bit;
    }
    apply_irqs(i2c, st);
    program(i2c, st, true);
    return FW_OK;
}

static void dma_off(I2C_TypeDef *i2c, struct i2c_slot *st)
{
    i2c->CR1 &= ~DMA_ALL;
    if (st->tx_route) {
        dma_stop(st->tx_route);
    }
    if (st->rx_route) {
        dma_stop(st->rx_route);
    }
}

/* The transfer is over: the controller goes back to idle, then `done` runs. */
static void master_end(I2C_TypeDef *i2c, struct i2c_slot *st, enum fw_status r, bool reset)
{
    i2c_done_fn done = st->done;
    size_t moved = st->moved;

    dma_off(i2c, st);
    st->phase = PH_IDLE;
    if (reset) {
        i2c_reset(i2c);
    } else {
        i2c->CR2 &= ~(I2C_CR2_SADD | I2C_CR2_NBYTES | I2C_CR2_RELOAD | I2C_CR2_RD_WRN |
                      I2C_CR2_AUTOEND);
    }
    apply_irqs(i2c, st);
    st->done = NULL;
    st->result = r;
    if (done) {
        done(i2c, r, moved);
    }
}

static void master_irq(I2C_TypeDef *i2c, struct i2c_slot *st, uint32_t isr, uint32_t cr1)
{
    /* BERR is spurious in master mode (see wait_isr): cleared, and the
     * transfer goes on. */
    if (isr & I2C_ISR_BERR) {
        i2c->ICR = I2C_ICR_BERRCF;
    }
    if (isr & I2C_ISR_ARLO) {
        i2c->ICR = I2C_ICR_ARLOCF;
        master_end(i2c, st, FW_ERR_BUS, true);
        return;
    }
    if ((isr & I2C_ISR_NACKF) && (cr1 & I2C_CR1_NACKIE)) {
        /* The block sends the STOP itself; the transfer ends on STOPF. */
        i2c->ICR = I2C_ICR_NACKCF;
        st->err = FW_ERR_NACK;
        flush_txdr(i2c);
        isr &= ~(I2C_ISR_RXNE | I2C_ISR_TXIS | I2C_ISR_TCR | I2C_ISR_TC);
    }
    if ((isr & I2C_ISR_RXNE) && (cr1 & I2C_CR1_RXIE)) {
        uint8_t b = (uint8_t)i2c->RXDR;
        if (st->pos < st->rx_len) {
            st->rx[st->pos++] = b;
            st->moved++;
        }
    } else if ((isr & I2C_ISR_TXIS) && (cr1 & I2C_CR1_TXIE) && !(isr & I2C_ISR_TC)) {
        if (st->pos < st->tx_len) {
            i2c->TXDR = st->tx[st->pos++];
            st->moved++;
        }
    } else if ((isr & I2C_ISR_TCR) && (cr1 & I2C_CR1_TCIE)) {
        if (st->left) {
            program(i2c, st, false);
        } else {
            /* Size mismatch (HAL: HAL_I2C_ERROR_SIZE): cannot happen with the
             * counts above; end it rather than stretch the clock for ever. */
            i2c->CR2 |= I2C_CR2_STOP;
            st->err = FW_ERR_BUS;
        }
    } else if ((isr & I2C_ISR_TC) && (cr1 & I2C_CR1_TCIE)) {
        if (st->phase == PH_WRITE && st->rx_len && !st->left) {
            i2c->CR1 &= ~I2C_CR1_TXDMAEN;
            if (st->tx_route) {
                st->moved += st->tx_len;
                dma_stop(st->tx_route);
            }
            enum fw_status r = phase_begin(i2c, st, PH_READ);
            if (r != FW_OK) {
                i2c->CR2 |= I2C_CR2_STOP;
                st->err = r;
            }
        } else {
            i2c->CR2 |= I2C_CR2_STOP;
        }
    }
    if ((isr & I2C_ISR_STOPF) && (cr1 & I2C_CR1_STOPIE)) {
        i2c->ICR = I2C_ICR_STOPCF;
        flush_txdr(i2c);
        enum fw_status r = st->err;
        if (st->phase == PH_READ && st->rx_route) {
            st->moved += st->rx_len - dma_remaining(st->rx_route);
        } else if (st->phase == PH_WRITE && st->tx_route) {
            st->moved += st->tx_len - dma_remaining(st->tx_route);
        }
        /* Not everything went: the device stopped it (HAL_I2C_ERROR_AF). */
        if (r == FW_OK && ((st->phase == PH_WRITE && st->rx_len) || st->left ||
                           (!st->rx_route && st->phase == PH_READ && st->pos != st->rx_len) ||
                           (!st->tx_route && st->phase == PH_WRITE && st->pos != st->tx_len))) {
            r = FW_ERR_NACK;
        }
        master_end(i2c, st, r, false);
    }
}

/* ---- Target mode: ST's HAL, I2C_Slave_ISR_IT and I2C_ITAddrCplt, with the
 * buffers given from the handler at the address match. */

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

static void target_irq(I2C_TypeDef *i2c, struct i2c_slot *st, uint32_t isr, uint32_t cr1)
{
    if (isr & I2C_ISR_BERR) {
        i2c->ICR = I2C_ICR_BERRCF;
    }
    if (isr & I2C_ISR_ARLO) {
        i2c->ICR = I2C_ICR_ARLOCF;
    }
    if ((isr & I2C_ISR_ADDR) && (cr1 & I2C_CR1_ADDRIE)) {
        /* A repeated START ends the phase before it. */
        target_phase_end(st, i2c);
        bool read = (isr & I2C_ISR_DIR) != 0u;
        st->tphase = read ? PH_READ : PH_WRITE;
        st->tn = 0;
        st->trx = NULL;
        st->trx_len = 0;
        st->ttx = NULL;
        st->ttx_len = 0;
        st->tgt(i2c, read ? I2C_TARGET_READ_REQ : I2C_TARGET_WRITE_REQ, 0u);
        if (read) {
            flush_txdr(i2c); /* RM0091: TXIS must come for the first byte */
        } else if (!st->trx_len) {
            i2c->CR2 |= I2C_CR2_NACK; /* nowhere to put the first byte */
        }
        i2c->ICR = I2C_ICR_ADDRCF; /* releases SCL */
        return;
    }
    if ((isr & I2C_ISR_RXNE) && (cr1 & I2C_CR1_RXIE)) {
        uint8_t b = (uint8_t)i2c->RXDR;
        if (st->tn < st->trx_len) {
            st->trx[st->tn++] = b;
        } else {
            st->lost++;
        }
        if (st->tn >= st->trx_len) {
            i2c->CR2 |= I2C_CR2_NACK; /* no room for the next one */
        }
    }
    if ((isr & I2C_ISR_TXIS) && (cr1 & I2C_CR1_TXIE)) {
        if (st->tn < st->ttx_len) {
            i2c->TXDR = st->ttx[st->tn++];
        } else {
            i2c->TXDR = 0xFFu;
            st->lost++;
        }
    }
    if (isr & I2C_ISR_NACKF) {
        /* The master NACKs the last byte it reads: the normal end of a read. */
        i2c->ICR = I2C_ICR_NACKCF;
    }
    if ((isr & I2C_ISR_STOPF) && (cr1 & I2C_CR1_STOPIE)) {
        i2c->ICR = I2C_ICR_STOPCF;
        flush_txdr(i2c);
        target_phase_end(st, i2c);
    }
}

static void i2c_dispatch(I2C_TypeDef *i2c, struct i2c_slot *st)
{
    uint32_t isr = i2c->ISR, cr1 = i2c->CR1;
    if (st->phase != PH_IDLE) {
        master_irq(i2c, st, isr, cr1);
    } else if (st->tgt) {
        target_irq(i2c, st, isr, cr1);
    } else {
        /* Nothing is waiting for this: switch it off rather than loop. */
        i2c->CR1 &= ~IE_ALL;
    }
}

/* Weak, so an application's own I2C_<INST>_ISR replaces it (see tim.c). The
 * chips with a separate error line name it I2C_<INST>_ER_ISR. */
#define I2C_HANDLER(stem)                                       \
    void stem##_ISR(void);                                      \
    __attribute__((weak)) void stem##_ISR(void)                 \
    {                                                           \
        i2c_dispatch(stem##_REG, &i2c_slots[SLOT_##stem]);      \
    }
I2C_VECTORS(I2C_HANDLER)
#ifdef CHIP_I2C_SPLIT_IRQ
#define I2C_ER_HANDLER(stem)                                    \
    void stem##_ER_ISR(void);                                   \
    __attribute__((weak)) void stem##_ER_ISR(void)              \
    {                                                           \
        i2c_dispatch(stem##_REG, &i2c_slots[SLOT_##stem]);      \
    }
I2C_VECTORS(I2C_ER_HANDLER)
#endif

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
    if (st->phase != PH_IDLE || st->tphase != PH_IDLE || (i2c->ISR & I2C_ISR_BUSY)) {
        __set_PRIMASK(primask);
        return FW_ERR_BUSY;
    }
    st->phase = PH_WRITE; /* claimed; nothing happens before the START below */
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
    enum fw_status r = FW_OK;
    if (!tx_len && !rx_len) {
        /* Address probe, as in transfer_polled(): NBYTES = 0 with AUTOEND. */
        st->left = 0;
        st->pos = 0;
        apply_irqs(i2c, st);
        i2c->CR2 = ((uint32_t)addr << 1) | I2C_CR2_AUTOEND | I2C_CR2_START;
    } else {
        r = phase_begin(i2c, st, tx_len ? PH_WRITE : PH_READ);
        if (r != FW_OK) {
            dma_off(i2c, st);
            st->phase = PH_IDLE;
            apply_irqs(i2c, st);
            st->done = NULL;
        }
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
    /* OAR1 can only change while OA1EN is clear (RM0091). */
    i2c->OAR1 = 0;
    i2c->OAR1 = I2C_OAR1_OA1EN | ((uint32_t)addr << 1);
    st->tphase = PH_IDLE;
    st->lost = 0;
    st->tgt = handler;
    i2c->ICR = I2C_ICR_ADDRCF | I2C_ICR_STOPCF | I2C_ICR_NACKCF;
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
    i2c->OAR1 = 0;
    i2c->CR2 &= ~I2C_CR2_NACK;
    apply_irqs(i2c, st);
    __set_PRIMASK(primask);
}

#include "i2c_common.inc"
