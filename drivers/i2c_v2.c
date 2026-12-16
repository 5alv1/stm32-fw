/* i2c_v2.c - I2C with TIMINGR and automatic sequencing (F0, G0, G5, L4, L5). */
#include "i2c.h"

#define CHUNK_MAX 255u /* CR2.NBYTES is 8 bits; longer transfers use RELOAD */

void i2c_setup(I2C_TypeDef *i2c, uint32_t timing)
{
    i2c->CR1 = 0;
    i2c->TIMINGR = timing;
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

static enum fw_status transfer(I2C_TypeDef *i2c, uint8_t addr, const uint8_t *tx, size_t tx_len,
                               uint8_t *rx, size_t rx_len)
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
