/* i2c_common.inc - the background-transfer calls that do not depend on the I2C IP version;
 * included at the end of i2c_v1.c and i2c_v2.c (which define i2c_abort()). */

/* ---- Bus recovery (I2C-bus specification, UM10204 3.1.16) ------------------ */
#define RECOVER_HALF_US 5u /* half an SCL period */
/* SCL pulses at most: 9 free a device in the middle of a byte; the rest is room
 * for STOPs that do not go through. */
#define RECOVER_CLOCKS 18u

/* Drive (or release) a line and give it half a period. */
static void recover_set(pin_t p, bool high)
{
    pin_write(p, high);
    fw_delay_us(RECOVER_HALF_US);
}

/* Release SCL and wait for it: a device may stretch the clock. */
static enum fw_status recover_scl_high(pin_t scl)
{
    pin_write(scl, true);
    enum fw_status r = fw_wait_set(&gpio_port(scl)->IDR, 1u << (scl & 15u));
    fw_delay_us(RECOVER_HALF_US);
    return r;
}

/* Switch a pin's mode only, so that AF number, pull and speed survive. Returns
 * the old mode. */
static uint32_t recover_mode(pin_t p, uint32_t mode)
{
    GPIO_TypeDef *g = gpio_port(p);
    unsigned s = (p & 15u) * 2u;
    uint32_t old = (g->MODER >> s) & 3u;
    g->MODER = (g->MODER & ~(3u << s)) | (mode << s);
    return old;
}

enum fw_status i2c_bus_recover(pin_t scl, pin_t sda)
{
    GPIO_CLK_ENABLE(scl >> 4);
    GPIO_CLK_ENABLE(sda >> 4);
    /* Released and open-drain before they become outputs. */
    pin_write(scl, true);
    pin_write(sda, true);
    gpio_port(scl)->OTYPER |= 1u << (scl & 15u);
    gpio_port(sda)->OTYPER |= 1u << (sda & 15u);
    uint32_t scl_mode = recover_mode(scl, GPIO_OUT);
    uint32_t sda_mode = recover_mode(sda, GPIO_OUT);

    enum fw_status r = FW_ERR_TIMEOUT;
    for (unsigned n = 0; n < RECOVER_CLOCKS; n++) {
        if (recover_scl_high(scl) != FW_OK) {
            break;
        }
        if (pin_read(sda)) {
            /* STOP: SDA rises while SCL is high. It fails if the device drives
             * the next bit low; then go on clocking. */
            recover_set(scl, false);
            recover_set(sda, false);
            if (recover_scl_high(scl) != FW_OK) {
                break;
            }
            recover_set(sda, true);
            if (pin_read(sda)) {
                r = FW_OK;
                break;
            }
        } else {
            recover_set(scl, false);
        }
    }

    pin_write(scl, true);
    pin_write(sda, true);
    (void)recover_mode(scl, scl_mode);
    (void)recover_mode(sda, sda_mode);
    return r;
}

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
