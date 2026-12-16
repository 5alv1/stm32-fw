/* i2c_v1.c - I2C with CR1/SR1/SR2 event sequencing (F1, F2, F4, L1).
 *
 * Reading is delicate on this block: for 1 and 2 bytes, ACK/POS/STOP must be
 * set at exact points around clearing ADDR (reference manual, "master
 * receiver"), so those few steps run with interrupts masked. */
#include "i2c.h"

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

static enum fw_status transfer(I2C_TypeDef *i2c, uint8_t addr, const uint8_t *tx, size_t tx_len,
                               uint8_t *rx, size_t rx_len)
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
