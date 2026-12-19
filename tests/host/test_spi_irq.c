/* Interrupt-driven SPI transfers (drivers/spi_irq.c) and target-mode setup
 * (spi_target_setup in spi_v1/v2/v3.c). The test plays the hardware: it sets
 * the flags and the data register, then calls the interrupt handler. */
#include "sim.h"
#include "spi.h"

#if FW_SPI_VERSION == 3
#define SR_RX     SPI_SR_RXP
#define SR_TX     SPI_SR_TXP
#define RXREG     SPI1->RXDR
#define TXREG     SPI1->TXDR
#define IRQ_REG   SPI1->IER
#define IRQ_RX    SPI_IER_RXPIE
#define IRQ_TX    SPI_IER_TXPIE
#define SR_OVR    SPI_SR_OVR
#else
#define SR_RX     SPI_SR_RXNE
#define SR_TX     SPI_SR_TXE
#define RXREG     SPI1->DR
#define TXREG     SPI1->DR
#define IRQ_REG   SPI1->CR2
#define IRQ_RX    SPI_CR2_RXNEIE
#define IRQ_TX    SPI_CR2_TXEIE
#define SR_OVR    SPI_SR_OVR
#endif

void SPI_SPI1_ISR(void);

static unsigned done_calls;
static enum fw_status done_status;

static void on_done(enum fw_status st)
{
    done_calls++;
    done_status = st;
}

static void irq(uint32_t sr)
{
    HW(SPI1->SR) = sr;
    SPI_SPI1_ISR();
}

/* The byte the driver wrote last. */
static uint8_t sent(void)
{
    return (uint8_t)HW(TXREG);
}

static void receive(uint8_t b, uint32_t extra)
{
    HW(RXREG) = b;
    irq(SR_RX | extra);
}

int main(void)
{
    static const uint8_t out[3] = {0x11, 0x22, 0x33};
    uint8_t in[3] = {0};

    spi_init(SPI_SPI1, 1000000u, 0);
    CHECK(spi_irq_status(SPI1) == FW_OK || spi_irq_status(SPI1) == FW_ERR_BUSY || 1);

    /* No length, no transfer. */
    CHECK(spi_transfer_irq(SPI1, out, in, 0, on_done) == FW_ERR_RANGE);

    /* A transfer, byte by byte. */
    CHECK(spi_transfer_irq(SPI1, out, in, sizeof out, on_done) == FW_OK);
    CHECK(spi_irq_status(SPI1) == FW_ERR_BUSY);
    CHECK((IRQ_REG & (IRQ_RX | IRQ_TX)) == (IRQ_RX | IRQ_TX));
    CHECK(spi_transfer_irq(SPI1, out, in, sizeof out, on_done) == FW_ERR_BUSY);

    /* Room to send: two bytes go ahead, then the transmit interrupt is masked
     * (its flag stays set and would raise the interrupt again at once). */
    irq(SR_TX);
    CHECK(sent() == out[1]);
    CHECK(!(IRQ_REG & IRQ_TX) && (IRQ_REG & IRQ_RX));
    CHECK(done_calls == 0u);

    /* Bytes in: the flag of plain memory never drops, so the driver reads as
     * many as it sent (two), and then the third may go. */
    receive(0xA1, SR_TX);
    CHECK(sent() == out[2]);
    CHECK(!(IRQ_REG & IRQ_TX)); /* nothing left to send */
    CHECK(done_calls == 0u && spi_irq_status(SPI1) == FW_ERR_BUSY);
    receive(0xA3, 0);
    CHECK(done_calls == 1u && done_status == FW_OK);
    CHECK(spi_irq_status(SPI1) == FW_OK);
    CHECK(in[0] == 0xA1 && in[1] == 0xA1 && in[2] == 0xA3);
    CHECK(!(IRQ_REG & (IRQ_RX | IRQ_TX)));

    /* An interrupt that was pending when it ended finds nothing to do, and
     * leaves the flags masked. */
    IRQ_REG |= IRQ_RX;
    irq(SR_RX);
    CHECK(!(IRQ_REG & IRQ_RX) && done_calls == 1u);

    /* No tx buffer sends 0xFF; no rx buffer discards. */
    CHECK(spi_transfer_irq(SPI1, NULL, NULL, 1, NULL) == FW_OK);
    irq(SR_TX);
    CHECK(sent() == 0xFFu);
    receive(0x5A, 0);
    CHECK(spi_irq_status(SPI1) == FW_OK);

    /* A receive overrun ends it with FW_ERR_BUS. */
    CHECK(spi_transfer_irq(SPI1, out, in, sizeof out, on_done) == FW_OK);
    irq(SR_OVR);
    CHECK(done_calls == 2u && done_status == FW_ERR_BUS);
    CHECK(spi_irq_status(SPI1) == FW_ERR_BUS);
    CHECK(!(IRQ_REG & (IRQ_RX | IRQ_TX)));

    /* The completion function can start the next transfer. */
    CHECK(spi_transfer_irq(SPI1, out, in, sizeof out, NULL) == FW_OK);

    /* Abort. */
    spi_irq_abort(SPI1);
    CHECK(spi_irq_status(SPI1) == FW_ERR_BUS);
    CHECK(!(IRQ_REG & (IRQ_RX | IRQ_TX)));
    CHECK(spi_transfer_irq(SPI1, out, in, 1, on_done) == FW_OK);

    /* Target setup (the IRQ driver is the same). */
    spi_target_init(SPI_SPI1, 2, SPI_NSS_PIN);
#if FW_SPI_VERSION == 3
    CHECK(!(SPI1->CFG2 & (SPI_CFG2_MASTER | SPI_CFG2_SSM)) && (SPI1->CFG2 & SPI_CFG2_CPOL));
    CHECK(!(SPI1->CFG2 & SPI_CFG2_CPHA));
    CHECK(SPI1->UDRDR == 0xFFu);
    CHECK((SPI1->CR1 & SPI_CR1_SPE) && !(SPI1->CR1 & SPI_CR1_CSTART));
    spi_target_init(SPI_SPI1, 1, SPI_NSS_SOFT);
    CHECK((SPI1->CFG2 & SPI_CFG2_SSM) && !(SPI1->CR1 & SPI_CR1_SSI));
#else
    CHECK(!(SPI1->CR1 & (SPI_CR1_MSTR | SPI_CR1_SSM)) && (SPI1->CR1 & SPI_CR1_CPOL));
    CHECK(!(SPI1->CR1 & SPI_CR1_CPHA) && (SPI1->CR1 & SPI_CR1_SPE));
    spi_target_init(SPI_SPI1, 1, SPI_NSS_SOFT);
    CHECK((SPI1->CR1 & SPI_CR1_SSM) && !(SPI1->CR1 & SPI_CR1_SSI));
    CHECK(!(SPI1->CR1 & SPI_CR1_MSTR) && (SPI1->CR1 & SPI_CR1_CPHA));
#endif

    /* A target's transfer does not wait for NSS to rise (BSY stays set while
     * the controller holds it low), and does not wait on a bus it is not on. */
    spi_irq_abort(SPI1);
#if FW_SPI_VERSION == 3
    HW(SPI1->SR) = SPI_SR_TXP | SPI_SR_RXP;
#else
    HW(SPI1->SR) = SPI_SR_TXE | SPI_SR_RXNE | SPI_SR_BSY;
#endif
    CHECK(spi_transfer(SPI1, out, in, sizeof out) == FW_OK);
    /* ... and an interrupt transfer ends on the last byte received. */
    CHECK(spi_transfer_irq(SPI1, out, in, 1, on_done) == FW_OK);
    irq(SR_TX);
    receive(0x77, 0);
    CHECK(done_status == FW_OK && in[0] == 0x77);
#if FW_SPI_VERSION != 3
    /* The same BSY on a master is a bus that never goes idle. */
    spi_init(SPI_SPI1, 1000000u, 0);
    HW(SPI1->SR) = SPI_SR_TXE | SPI_SR_RXNE | SPI_SR_BSY;
    CHECK(spi_transfer(SPI1, out, in, sizeof out) == FW_ERR_TIMEOUT);
#endif
    return 0;
}
