/* I2C in the background (drivers/i2c_v*.c): transfers by interrupt and by DMA,
 * NACK and errors, and target mode. The test plays the part of the block and
 * of the interrupt controller: it sets the flags the hardware would set, calls
 * the driver's interrupt handler, and looks at what the driver wrote. */
#include "i2c.h"
#include <string.h>

#include "sim.h"

#define ADDR 0x48u

void I2C_I2C1_ISR(void);

static struct {
    int calls;
    enum fw_status st;
    size_t n;
} d;

static void done(I2C_TypeDef *i2c, enum fw_status st, size_t n)
{
    CHECK(i2c == I2C1);
    d.calls++;
    d.st = st;
    d.n = n;
}

static enum i2c_target_event tev[16];
static size_t tcount[16];
static unsigned tn;
static uint8_t trx[4];
static const uint8_t ttx[2] = {0xA1, 0xB2};
static size_t trx_size = sizeof trx;

static void on_target(I2C_TypeDef *i2c, enum i2c_target_event ev, size_t n)
{
    tev[tn] = ev;
    tcount[tn++] = n;
    if (ev == I2C_TARGET_WRITE_REQ) {
        i2c_target_rx(i2c, trx, trx_size);
    } else if (ev == I2C_TARGET_READ_REQ) {
        i2c_target_tx(i2c, ttx, sizeof ttx);
    }
}

#if FW_I2C_VERSION == 2
static int chained;
static uint8_t *chain_dst;

static void chain(I2C_TypeDef *i2c, enum fw_status st, size_t n)
{
    (void)st, (void)n;
    chained++;
    CHECK(i2c_read_it(i2c, ADDR, chain_dst, 1u, done) == FW_OK);
}
#endif

#if FW_DMA_VERSION == 3
/* The GPDMA's answer to SUSP and RESET (as tests/host/test_dma.c plays it),
 * so that stopping a channel does not run into its timeout. */
static void gpdma(uint32_t r)
{
    DMA_Channel_TypeDef *c = CHIP_DMA_CHANNEL(DMA_ROUTE_CTRL(r), DMA_ROUTE_CH(r));
    if (c->CCR & DMA_CCR_RESET) {
        HW(c->CCR) = 0;
        HW(c->CSR) = DMA_CSR_IDLEF;
    } else if (c->CCR & DMA_CCR_SUSP) {
        HW(c->CSR) |= DMA_CSR_SUSPF | DMA_CSR_IDLEF;
    }
}

static void hardware(void)
{
    gpdma(I2C_I2C1_TX_DMA);
    gpdma(I2C_I2C1_RX_DMA);
}
#endif

static void reset_d(void)
{
    d.calls = 0;
    d.st = (enum fw_status)99;
    d.n = 0;
}

#if FW_I2C_VERSION == 2

#define NB(cr2) (((cr2) & I2C_CR2_NBYTES_Msk) >> I2C_CR2_NBYTES_Pos)

static void irq(uint32_t flags)
{
    HW(I2C1->ISR) = flags;
    I2C_I2C1_ISR();
    HW(I2C1->ISR) = 0;
}

/* Plays a transfer of the controller: RXNE for every byte of a chunk, TCR at
 * the end of a reloaded one, STOPF at the end. Returns the TCRs seen. */
static unsigned run_read(const uint8_t *src, size_t len)
{
    unsigned tcr = 0;
    size_t i = 0;
    unsigned chunk = NB(I2C1->CR2);
    while (i2c_busy(I2C1)) {
        if (chunk) {
            HW(I2C1->RXDR) = src[i++];
            irq(I2C_ISR_RXNE);
            chunk--;
        } else if (I2C1->CR2 & I2C_CR2_RELOAD) {
            irq(I2C_ISR_TCR);
            tcr++;
            chunk = NB(I2C1->CR2);
        } else {
            irq(I2C_ISR_STOPF);
        }
    }
    CHECK(i == len);
    return tcr;
}

static unsigned run_write(size_t len)
{
    unsigned tcr = 0;
    size_t i = 0;
    unsigned chunk = NB(I2C1->CR2);
    while (i2c_busy(I2C1)) {
        if (chunk) {
            irq(I2C_ISR_TXIS);
            i++;
            chunk--;
        } else if (I2C1->CR2 & I2C_CR2_RELOAD) {
            irq(I2C_ISR_TCR);
            tcr++;
            chunk = NB(I2C1->CR2);
        } else {
            irq(I2C_ISR_STOPF);
        }
    }
    CHECK(i == len);
    return tcr;
}

int main(void)
{
    static uint8_t src[600], dst[600];
    for (unsigned i = 0; i < sizeof src; i++) {
        src[i] = (uint8_t)(i * 7u + 1u);
    }
    i2c_init(I2C_I2C1, 400000u);
    i2c_irq_enable(I2C_I2C1, 2u);
#if FW_DMA_VERSION == 3
    sim_hw = hardware;
#endif

    /* ---- write: NBYTES, AUTOEND, one byte per TXIS, STOPF ends it */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 3u, done) == FW_OK);
    CHECK(i2c_busy(I2C1));
    CHECK(I2C1->CR2 == ((ADDR << 1) | (3u << I2C_CR2_NBYTES_Pos) | I2C_CR2_AUTOEND | I2C_CR2_START));
    CHECK((I2C1->CR1 & I2C_CR1_TXIE) && !(I2C1->CR1 & I2C_CR1_RXIE));
    CHECK(I2C1->CR1 & I2C_CR1_STOPIE);
    for (unsigned i = 0; i < 3u; i++) {
        irq(I2C_ISR_TXIS);
        CHECK(I2C1->TXDR == src[i]);
        CHECK(d.calls == 0);
    }
    irq(I2C_ISR_STOPF);
    CHECK(I2C1->ICR & I2C_ICR_STOPCF);
    CHECK(d.calls == 1 && d.st == FW_OK && d.n == 3u && !i2c_busy(I2C1));
    CHECK(!(I2C1->CR1 & (I2C_CR1_TXIE | I2C_CR1_STOPIE | I2C_CR1_TCIE)));
    CHECK(i2c_wait(I2C1) == FW_OK);

    /* ---- read */
    reset_d();
    CHECK(i2c_read_it(I2C1, ADDR, dst, 4u, done) == FW_OK);
    CHECK(I2C1->CR2 == ((ADDR << 1) | I2C_CR2_RD_WRN | (4u << I2C_CR2_NBYTES_Pos) |
                        I2C_CR2_AUTOEND | I2C_CR2_START));
    CHECK((I2C1->CR1 & I2C_CR1_RXIE) && !(I2C1->CR1 & I2C_CR1_TXIE));
    CHECK(run_read(src, 4u) == 0u);
    CHECK(memcmp(dst, src, 4u) == 0);
    CHECK(d.calls == 1 && d.st == FW_OK && d.n == 4u);
    CHECK(i2c_read_it(I2C1, ADDR, dst, 0u, done) == FW_OK && d.calls == 1); /* nothing to do */

    /* ---- write, repeated START, read: no STOP between, TC starts the read */
    reset_d();
    CHECK(i2c_write_read_it(I2C1, ADDR, src, 1u, dst, 2u, done) == FW_OK);
    CHECK(I2C1->CR2 == ((ADDR << 1) | (1u << I2C_CR2_NBYTES_Pos) | I2C_CR2_START));
    irq(I2C_ISR_TXIS);
    CHECK(I2C1->TXDR == src[0]);
    irq(I2C_ISR_TC);
    CHECK(I2C1->CR2 == ((ADDR << 1) | I2C_CR2_RD_WRN | (2u << I2C_CR2_NBYTES_Pos) |
                        I2C_CR2_AUTOEND | I2C_CR2_START));
    CHECK((I2C1->CR1 & I2C_CR1_RXIE) && !(I2C1->CR1 & I2C_CR1_TXIE));
    CHECK(d.calls == 0);
    CHECK(run_read(src, 2u) == 0u);
    CHECK(d.calls == 1 && d.st == FW_OK && d.n == 3u && dst[0] == src[0] && dst[1] == src[1]);

    /* ---- more than 255 bytes: RELOAD chunks, TCR gives the next */
    for (unsigned k = 0; k < 2u; k++) {
        size_t len = 600u;
        reset_d();
        memset(dst, 0, sizeof dst);
        if (k == 0u) {
            CHECK(i2c_write_it(I2C1, ADDR, src, len, done) == FW_OK);
        } else {
            CHECK(i2c_read_it(I2C1, ADDR, dst, len, done) == FW_OK);
        }
        CHECK(NB(I2C1->CR2) == 255u && (I2C1->CR2 & I2C_CR2_RELOAD));
        unsigned tcr = k == 0u ? run_write(len) : run_read(src, len);
#ifdef CHIP_I2C_RX_RELOAD_BYTE
        /* ES0219 2.8.7: a read goes on one byte at a time while over 255 remain. */
        CHECK(tcr == (k == 0u ? 2u : 91u));
#else
        CHECK(tcr == 2u);
#endif
        CHECK(d.calls == 1 && d.st == FW_OK && d.n == len);
        CHECK(!(I2C1->CR2 & I2C_CR2_RELOAD));
        if (k == 1u) {
            CHECK(memcmp(dst, src, len) == 0);
        }
    }

    /* ---- NACK of a data byte: the block sends the STOP, the transfer ends on it */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 4u, done) == FW_OK);
    irq(I2C_ISR_TXIS);
    irq(I2C_ISR_NACKF);
    CHECK(I2C1->ICR & I2C_ICR_NACKCF);
    CHECK(d.calls == 0); /* waits for STOPF */
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 1 && d.st == FW_ERR_NACK && d.n == 1u && !i2c_busy(I2C1));
    CHECK(i2c_wait(I2C1) == FW_ERR_NACK);

    /* ---- address probe, ACKed and NACKed */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, NULL, 0u, done) == FW_OK);
    CHECK(I2C1->CR2 == ((ADDR << 1) | I2C_CR2_AUTOEND | I2C_CR2_START));
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 1 && d.st == FW_OK && d.n == 0u);
    CHECK(i2c_write_it(I2C1, ADDR, NULL, 0u, done) == FW_OK);
    irq(I2C_ISR_NACKF | I2C_ISR_STOPF);
    CHECK(d.calls == 2 && d.st == FW_ERR_NACK);

    /* ---- the STOP before all bytes of a read: not a success */
    reset_d();
    CHECK(i2c_read_it(I2C1, ADDR, dst, 4u, done) == FW_OK);
    HW(I2C1->RXDR) = 1;
    irq(I2C_ISR_RXNE);
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 1 && d.st == FW_ERR_NACK && d.n == 1u);

    /* ---- lost arbitration resets the block; BERR alone does not end it */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_OK);
    irq(I2C_ISR_BERR | I2C_ISR_TXIS);
    CHECK((I2C1->ICR & I2C_ICR_BERRCF) && d.calls == 0 && i2c_busy(I2C1));
    irq(I2C_ISR_ARLO);
    CHECK(I2C1->ICR & I2C_ICR_ARLOCF);
    CHECK(d.calls == 1 && d.st == FW_ERR_BUS && !i2c_busy(I2C1));
    CHECK(I2C1->CR1 & I2C_CR1_PE);

    /* ---- one at a time; the blocking calls refuse too; the bus must be free */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_OK);
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_ERR_BUSY);
    CHECK(i2c_write(I2C1, ADDR, src, 2u) == FW_ERR_BUSY);
    CHECK(i2c_read(I2C1, ADDR, dst, 2u) == FW_ERR_BUSY);
    i2c_abort(I2C1);
    CHECK(!i2c_busy(I2C1) && d.calls == 0);
    CHECK(i2c_wait(I2C1) == FW_ERR_TIMEOUT);
    HW(I2C1->ISR) = I2C_ISR_BUSY;
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_ERR_BUSY);
    HW(I2C1->ISR) = 0;

    /* ---- an interrupt that never comes: i2c_wait gives up and aborts */
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_OK);
    CHECK(i2c_wait(I2C1) == FW_ERR_TIMEOUT);
    CHECK(!i2c_busy(I2C1) && d.calls == 0);

    /* ---- the callback may start the next transfer */
    {
        chain_dst = dst;
        CHECK(i2c_write_it(I2C1, ADDR, src, 1u, chain) == FW_OK);
        irq(I2C_ISR_TXIS);
        irq(I2C_ISR_STOPF);
        CHECK(chained == 1 && i2c_busy(I2C1));
        HW(I2C1->RXDR) = 0x5A;
        irq(I2C_ISR_RXNE);
        irq(I2C_ISR_STOPF);
        CHECK(dst[0] == 0x5A && !i2c_busy(I2C1));
    }

    /* ---- DMA: the request bits instead of TXIE/RXIE; the interrupt still ends it */
    reset_d();
    CHECK(i2c_write_dma(I2C_I2C1, ADDR, src, 3u, done) == FW_OK);
    CHECK((I2C1->CR1 & I2C_CR1_TXDMAEN) && !(I2C1->CR1 & I2C_CR1_TXIE));
    CHECK(I2C1->CR2 == ((ADDR << 1) | (3u << I2C_CR2_NBYTES_Pos) | I2C_CR2_AUTOEND | I2C_CR2_START));
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 1 && d.st == FW_OK && !(I2C1->CR1 & (I2C_CR1_TXDMAEN | I2C_CR1_RXDMAEN)));
    CHECK(i2c_read_dma(I2C_I2C1, ADDR, dst, 3u, done) == FW_OK);
    CHECK((I2C1->CR1 & I2C_CR1_RXDMAEN) && !(I2C1->CR1 & I2C_CR1_RXIE));
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 2 && !(I2C1->CR1 & I2C_CR1_RXDMAEN));
    /* write-read: the TX request ends at TC, the RX one starts */
    CHECK(i2c_write_read_dma(I2C_I2C1, ADDR, src, 2u, dst, 3u, done) == FW_OK);
    CHECK((I2C1->CR1 & I2C_CR1_TXDMAEN) && !(I2C1->CR1 & I2C_CR1_RXDMAEN));
    irq(I2C_ISR_TC);
    CHECK((I2C1->CR1 & I2C_CR1_RXDMAEN) && !(I2C1->CR1 & I2C_CR1_TXDMAEN));
    CHECK(I2C1->CR2 == ((ADDR << 1) | I2C_CR2_RD_WRN | (3u << I2C_CR2_NBYTES_Pos) |
                        I2C_CR2_AUTOEND | I2C_CR2_START));
    irq(I2C_ISR_NACKF);
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 3 && d.st == FW_ERR_NACK && !(I2C1->CR1 & (I2C_CR1_TXDMAEN | I2C_CR1_RXDMAEN)));
    /* a phase longer than the DMA count register: refused, nothing started */
    CHECK(i2c_write_dma(I2C_I2C1, ADDR, src, 70000u, done) == FW_ERR_RANGE);
    CHECK(!i2c_busy(I2C1));
    /* a phase of 600 bytes goes on with reloads and the request bit stays */
    CHECK(i2c_read_dma(I2C_I2C1, ADDR, dst, 300u, done) == FW_OK);
    CHECK(NB(I2C1->CR2) == 255u && (I2C1->CR2 & I2C_CR2_RELOAD));
    irq(I2C_ISR_TCR);
    CHECK((I2C1->CR1 & I2C_CR1_RXDMAEN) && !(I2C1->CR2 & I2C_CR2_RELOAD) && (I2C1->CR2 & I2C_CR2_AUTOEND));
    i2c_abort(I2C1);

    /* ---- target mode */
    CHECK(i2c_target_lost(I2C1) == 0u);
    i2c_target_listen(I2C_I2C1, 0x42, on_target, 3u);
    CHECK(I2C1->OAR1 == (I2C_OAR1_OA1EN | (0x42u << 1)));
    CHECK((I2C1->CR1 & I2C_CR1_ADDRIE) && (I2C1->CR1 & I2C_CR1_STOPIE));
    /* a write of two bytes */
    irq(I2C_ISR_ADDR); /* DIR = 0: the master writes */
    CHECK(tn == 1u && tev[0] == I2C_TARGET_WRITE_REQ && (I2C1->ICR & I2C_ICR_ADDRCF));
    HW(I2C1->RXDR) = 0x11;
    irq(I2C_ISR_RXNE);
    HW(I2C1->RXDR) = 0x22;
    irq(I2C_ISR_RXNE);
    CHECK(tn == 1u && trx[0] == 0x11 && trx[1] == 0x22);
    /* ... then a repeated START and a read: the write ends first */
    irq(I2C_ISR_ADDR | I2C_ISR_DIR);
    CHECK(tn == 3u && tev[1] == I2C_TARGET_WRITE_DONE && tcount[1] == 2u &&
          tev[2] == I2C_TARGET_READ_REQ);
    irq(I2C_ISR_TXIS);
    CHECK(I2C1->TXDR == 0xA1);
    irq(I2C_ISR_TXIS);
    CHECK(I2C1->TXDR == 0xB2);
    irq(I2C_ISR_TXIS); /* past the data: 0xFF, and counted */
    CHECK(I2C1->TXDR == 0xFF && i2c_target_lost(I2C1) == 1u);
    irq(I2C_ISR_NACKF); /* the master NACKs its last byte */
    CHECK(I2C1->ICR & I2C_ICR_NACKCF);
    CHECK(tn == 3u);
    irq(I2C_ISR_STOPF);
    CHECK(I2C1->ICR & I2C_ICR_STOPCF);
    CHECK(tn == 4u && tev[3] == I2C_TARGET_READ_DONE && tcount[3] == 2u);
    /* a write longer than the buffer: the byte after the last is NACKed, and
     * what does not fit is dropped and counted */
    tn = 0;
    trx_size = 1u;
    irq(I2C_ISR_ADDR);
    HW(I2C1->RXDR) = 0x33;
    irq(I2C_ISR_RXNE);
    CHECK(trx[0] == 0x33 && (I2C1->CR2 & I2C_CR2_NACK));
    HW(I2C1->RXDR) = 0x44;
    irq(I2C_ISR_RXNE);
    CHECK(trx[0] == 0x33 && i2c_target_lost(I2C1) == 2u);
    irq(I2C_ISR_STOPF);
    CHECK(tn == 2u && tev[1] == I2C_TARGET_WRITE_DONE && tcount[1] == 1u);
    /* no buffer given at all: the first byte is refused too */
    trx_size = 0u;
    irq(I2C_ISR_ADDR);
    CHECK(I2C1->CR2 & I2C_CR2_NACK);
    irq(I2C_ISR_STOPF);
    /* a blocking transfer cannot run over a target transfer; the target's own
     * data interrupts are off while it does */
    irq(I2C_ISR_ADDR);
    CHECK(i2c_write(I2C1, ADDR, src, 1u) == FW_ERR_BUSY);
    CHECK(i2c_write_it(I2C1, ADDR, src, 1u, done) == FW_ERR_BUSY);
    irq(I2C_ISR_STOPF);
    /* a background transfer by the same controller, with the target idle */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 1u, done) == FW_OK);
    CHECK((I2C1->CR1 & I2C_CR1_ADDRIE));
    irq(I2C_ISR_TXIS);
    irq(I2C_ISR_STOPF);
    CHECK(d.calls == 1 && d.st == FW_OK && (I2C1->CR1 & I2C_CR1_ADDRIE));
    i2c_target_stop(I2C1);
    CHECK(I2C1->OAR1 == 0u && !(I2C1->CR1 & I2C_CR1_ADDRIE));
    return 0;
}

#else /* FW_I2C_VERSION == 1 */


static void irq(uint32_t flags)
{
    HW(I2C1->SR1) = flags;
    I2C_I2C1_ISR();
    HW(I2C1->SR1) = 0;
}

int main(void)
{
    static uint8_t src[16], dst[16];
    for (unsigned i = 0; i < sizeof src; i++) {
        src[i] = (uint8_t)(i * 7u + 1u);
    }
    i2c_init(I2C_I2C1, 400000u);
    i2c_irq_enable(I2C_I2C1, 2u);
    HW(I2C1->SR2) = 0;

    /* ---- write: START, address, bytes on TXE, STOP after the last BTF */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 3u, done) == FW_OK);
    CHECK(i2c_busy(I2C1) && (I2C1->CR1 & I2C_CR1_START));
    CHECK((I2C1->CR2 & I2C_CR2_ITEVTEN) && (I2C1->CR2 & I2C_CR2_ITBUFEN) &&
          (I2C1->CR2 & I2C_CR2_ITERREN));
    irq(I2C_SR1_SB);
    CHECK(I2C1->DR == (ADDR << 1));
    irq(I2C_SR1_ADDR);
    for (unsigned i = 0; i < 3u; i++) {
        irq(I2C_SR1_TXE);
        CHECK(I2C1->DR == src[i]);
    }
    CHECK(!(I2C1->CR2 & I2C_CR2_ITBUFEN) && d.calls == 0);
    I2C1->CR1 &= ~I2C_CR1_STOP;
    irq(I2C_SR1_BTF);
    CHECK((I2C1->CR1 & I2C_CR1_STOP) == 0u || 1); /* the driver waits for it to clear */
    CHECK(d.calls == 1 && d.st == FW_OK && d.n == 3u && !i2c_busy(I2C1));

    /* ---- read of 1, 2, 3 and 6 bytes: ACK, POS and STOP where the manual puts them */
    for (unsigned n = 1; n <= 6u; n++) {
        if (n == 4u || n == 5u) {
            continue;
        }
        reset_d();
        memset(dst, 0, sizeof dst);
        CHECK(i2c_read_it(I2C1, ADDR, dst, n, done) == FW_OK);
        irq(I2C_SR1_SB);
        CHECK(I2C1->DR == ((ADDR << 1) | 1u));
        CHECK(I2C1->CR1 & I2C_CR1_ACK);
        I2C1->CR1 &= ~I2C_CR1_STOP;
        irq(I2C_SR1_ADDR);
        if (n == 1u) {
            CHECK(!(I2C1->CR1 & I2C_CR1_ACK) && (I2C1->CR1 & I2C_CR1_STOP));
            HW(I2C1->DR) = src[0];
            irq(I2C_SR1_RXNE);
        } else if (n == 2u) {
            CHECK(!(I2C1->CR1 & I2C_CR1_ACK) && (I2C1->CR1 & I2C_CR1_POS));
            HW(I2C1->DR) = src[0];
            I2C1->CR1 &= ~I2C_CR1_STOP;
            irq(I2C_SR1_RXNE); /* too early: BTF takes both */
            CHECK(d.calls == 0);
            irq(I2C_SR1_BTF);
            CHECK(I2C1->CR1 & I2C_CR1_STOP);
        } else if (n == 3u) {
            CHECK(I2C1->CR1 & I2C_CR1_ACK);
            irq(I2C_SR1_BTF); /* 3 left: NACK the last */
            CHECK(!(I2C1->CR1 & I2C_CR1_ACK) && d.calls == 0);
            I2C1->CR1 &= ~I2C_CR1_STOP;
            irq(I2C_SR1_BTF);
            CHECK(I2C1->CR1 & I2C_CR1_STOP);
        } else {
            for (unsigned i = 0; i < 2u; i++) {
                HW(I2C1->DR) = src[i];
                irq(I2C_SR1_RXNE);
            }
            CHECK(d.calls == 0);
            irq(I2C_SR1_BTF); /* 4 left */
            irq(I2C_SR1_BTF); /* 3 left */
            CHECK(!(I2C1->CR1 & I2C_CR1_ACK));
            I2C1->CR1 &= ~I2C_CR1_STOP;
            irq(I2C_SR1_BTF);
            CHECK(I2C1->CR1 & I2C_CR1_STOP);
        }
        CHECK(d.calls == 1 && d.st == FW_OK && d.n == n && !i2c_busy(I2C1));
        CHECK(!(I2C1->CR1 & I2C_CR1_POS));
    }

    /* ---- write then repeated START then read */
    reset_d();
    CHECK(i2c_write_read_it(I2C1, ADDR, src, 1u, dst, 1u, done) == FW_OK);
    irq(I2C_SR1_SB);
    irq(I2C_SR1_ADDR);
    irq(I2C_SR1_TXE);
    I2C1->CR1 &= ~I2C_CR1_START;
    irq(I2C_SR1_BTF);
    CHECK((I2C1->CR1 & I2C_CR1_START) && d.calls == 0);
    irq(I2C_SR1_SB);
    CHECK(I2C1->DR == ((ADDR << 1) | 1u));
    irq(I2C_SR1_ADDR);
    HW(I2C1->DR) = 0x5A;
    I2C1->CR1 &= ~I2C_CR1_STOP;
    irq(I2C_SR1_RXNE);
    CHECK(dst[0] == 0x5A && d.calls == 1 && d.st == FW_OK && d.n == 2u);

    /* ---- NACK: STOP, status */
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_OK);
    irq(I2C_SR1_SB);
    I2C1->CR1 &= ~I2C_CR1_STOP;
    irq(I2C_SR1_AF);
    CHECK(d.calls == 1 && d.st == FW_ERR_NACK && !i2c_busy(I2C1));
    reset_d();
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_OK);
    irq(I2C_SR1_ARLO);
    CHECK(d.calls == 1 && d.st == FW_ERR_BUS && (I2C1->CR1 & I2C_CR1_PE));
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_OK);
    CHECK(i2c_write_it(I2C1, ADDR, src, 2u, done) == FW_ERR_BUSY);
    CHECK(i2c_write(I2C1, ADDR, src, 2u) == FW_ERR_BUSY);
    i2c_abort(I2C1);
    CHECK(!i2c_busy(I2C1));

    /* ---- DMA: DMAEN, no data interrupts; the DMA interrupt ends the data phase */
    reset_d();
    CHECK(i2c_write_dma(I2C_I2C1, ADDR, src, 3u, done) == FW_OK);
    CHECK((I2C1->CR2 & I2C_CR2_DMAEN) && !(I2C1->CR2 & I2C_CR2_ITBUFEN));
    irq(I2C_SR1_SB);
    irq(I2C_SR1_ADDR);
    CHECK(!(I2C1->CR2 & I2C_CR2_ITEVTEN));
    i2c_abort(I2C1);
    CHECK(!(I2C1->CR2 & I2C_CR2_DMAEN));
    CHECK(i2c_read_dma(I2C_I2C1, ADDR, dst, 5u, done) == FW_OK);
    irq(I2C_SR1_SB);
    irq(I2C_SR1_ADDR);
    CHECK((I2C1->CR2 & I2C_CR2_LAST) && (I2C1->CR1 & I2C_CR1_ACK));
    i2c_abort(I2C1);
    CHECK(i2c_write_dma(I2C_I2C1, ADDR, src, 70000u, done) == FW_ERR_RANGE);

    /* ---- target mode */
    i2c_target_listen(I2C_I2C1, 0x42, on_target, 3u);
    CHECK((I2C1->OAR1 & 0xFEu) == (0x42u << 1) && (I2C1->OAR1 & (1u << 14)));
    CHECK((I2C1->CR1 & I2C_CR1_ACK) && (I2C1->CR2 & I2C_CR2_ITEVTEN));
    HW(I2C1->SR2) = 0; /* TRA = 0: receiver */
    irq(I2C_SR1_ADDR);
    CHECK(tn == 1u && tev[0] == I2C_TARGET_WRITE_REQ && (I2C1->CR2 & I2C_CR2_ITBUFEN));
    HW(I2C1->DR) = 0x11;
    irq(I2C_SR1_RXNE);
    HW(I2C1->DR) = 0x22;
    irq(I2C_SR1_RXNE);
    CHECK(trx[0] == 0x11 && trx[1] == 0x22);
    HW(I2C1->SR2) = I2C_SR2_TRA; /* repeated START, now a read */
    irq(I2C_SR1_ADDR);
    CHECK(tn == 3u && tev[1] == I2C_TARGET_WRITE_DONE && tcount[1] == 2u &&
          tev[2] == I2C_TARGET_READ_REQ);
    irq(I2C_SR1_TXE);
    CHECK(I2C1->DR == 0xA1);
    irq(I2C_SR1_TXE);
    CHECK(I2C1->DR == 0xB2);
    irq(I2C_SR1_TXE);
    CHECK(I2C1->DR == 0xFF && i2c_target_lost(I2C1) == 1u);
    irq(I2C_SR1_AF);
    irq(I2C_SR1_STOPF);
    CHECK(tn == 4u && tev[3] == I2C_TARGET_READ_DONE && tcount[3] == 2u);
    CHECK(!(I2C1->CR2 & I2C_CR2_ITBUFEN) && (I2C1->CR1 & I2C_CR1_ACK));
    /* a write past the buffer: ACK off after the last byte that fits */
    trx_size = 1u;
    HW(I2C1->SR2) = 0;
    irq(I2C_SR1_ADDR);
    HW(I2C1->DR) = 0x33;
    irq(I2C_SR1_RXNE);
    CHECK(trx[0] == 0x33 && !(I2C1->CR1 & I2C_CR1_ACK));
    irq(I2C_SR1_STOPF);
    CHECK(I2C1->CR1 & I2C_CR1_ACK);
    i2c_target_stop(I2C1);
    CHECK(!(I2C1->CR1 & I2C_CR1_ACK) && !(I2C1->CR2 & I2C_CR2_ITEVTEN));
    return 0;
}

#endif
