/* i2c_common.inc - the background-transfer calls that do not depend on the I2C IP version;
 * included at the end of i2c_v1.c and i2c_v2.c (which define i2c_abort()). */

enum fw_status i2c_write_it(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len,
                            i2c_done_fn done)
{
    return i2c_xfer(i2c, addr, data, len, NULL, 0u, 0u, 0u, done);
}

enum fw_status i2c_read_it(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len,
                           i2c_done_fn done)
{
    return len ? i2c_xfer(i2c, addr, NULL, 0u, data, len, 0u, 0u, done) : FW_OK;
}

enum fw_status i2c_write_read_it(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                                 void *rx, size_t rx_len, i2c_done_fn done)
{
    return i2c_xfer(i2c, addr, tx, tx_len, rx, rx_len, 0u, 0u, done);
}

bool i2c_busy(I2C_TypeDef *i2c)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    return st && st->phase != PH_IDLE;
}

/* Changes while the transfer moves (a DMA phase counts in the channel). */
static size_t progress(const struct i2c_slot *st)
{
    size_t n = st->moved + st->pos;
    if (st->phase == PH_READ && st->rx_route) {
        n += dma_remaining(st->rx_route);
    } else if (st->phase == PH_WRITE && st->tx_route) {
        n += dma_remaining(st->tx_route);
    }
    return n;
}

enum fw_status i2c_wait(I2C_TypeDef *i2c)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (!st) {
        return FW_ERR_RANGE;
    }
    uint32_t start = millis();
    size_t seen = progress(st);
    while (st->phase != PH_IDLE) {
        size_t now = progress(st);
        if (now != seen) {
            seen = now;
            start = millis();
        } else if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            i2c_abort(i2c);
            return FW_ERR_TIMEOUT;
        }
    }
    return st->result;
}

void i2c_irq_priority(I2C_TypeDef *i2c, uint32_t priority)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (st) {
        st->prio = priority;
    }
}

void i2c_target_rx(I2C_TypeDef *i2c, void *buf, size_t len)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (st) {
        st->trx = buf;
        st->trx_len = len;
        st->tn = 0;
    }
}

void i2c_target_tx(I2C_TypeDef *i2c, const void *data, size_t len)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    if (st) {
        st->ttx = data;
        st->ttx_len = len;
        st->tn = 0;
    }
}

size_t i2c_target_lost(I2C_TypeDef *i2c)
{
    struct i2c_slot *st = i2c_slot_of(i2c);
    return st ? st->lost : 0u;
}
