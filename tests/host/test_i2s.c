/* I2S (include/i2s.h, drivers/i2s_v1.c and i2s_v2.c): the divider arithmetic
 * against ST's HAL formula, the register values, and the DMA start and stop.
 * Chips whose SPI has no I2S have nothing to test. */
#include "sim.h"

#ifndef CHIP_HAS_I2S
int main(void)
{
    return 0;
}
#else
#include "i2s.h"

#ifdef I2S_I2S1_REG
#define STEM I2S_I2S1
#define REG  SPI1
#else
#define STEM I2S_I2S2
#define REG  SPI2
#endif

#if FW_I2S_VERSION == 1
#define CFGR(s)   ((s)->I2SCFGR)
#define DIV_OF(s) ((s)->I2SPR & SPI_I2SPR_I2SDIV)
#define ODD_OF(s) (((s)->I2SPR & SPI_I2SPR_ODD) != 0u)
#define MCK_OF(s) (((s)->I2SPR & SPI_I2SPR_MCKOE) != 0u)
#define ENABLED(s) (((s)->I2SCFGR & SPI_I2SCFGR_I2SE) != 0u)
#define TXDMA(s)  (((s)->CR2 & SPI_CR2_TXDMAEN) != 0u)
#define RXDMA(s)  (((s)->CR2 & SPI_CR2_RXDMAEN) != 0u)
#else
#define CFGR(s)   ((s)->I2SCFGR)
#define DIV_OF(s) (((s)->I2SCFGR & SPI_I2SCFGR_I2SDIV) >> SPI_I2SCFGR_I2SDIV_Pos)
#define ODD_OF(s) (((s)->I2SCFGR & SPI_I2SCFGR_ODD) != 0u)
#define MCK_OF(s) (((s)->I2SCFGR & SPI_I2SCFGR_MCKOE) != 0u)
#define ENABLED(s) (((s)->CR1 & SPI_CR1_SPE) != 0u)
#define TXDMA(s)  (((s)->CFG1 & SPI_CFG1_TXDMAEN) != 0u)
#define RXDMA(s)  (((s)->CFG1 & SPI_CFG1_RXDMAEN) != 0u)
#endif

#if FW_I2S_VERSION == 1 && defined(CFG_I2S_PLL_N)
/* F4: the PLLI2S start is in rcc.c (tests/host/test_clock.c runs it). */
static unsigned pll_starts;
void chip_i2s_pll_start(void)
{
    pll_starts++;
}
#endif

/* ST's HAL rounding (stm32g0xx_hal_i2s.c HAL_I2S_Init, no MCK): the packet
 * length is the bits of one frame. */
static uint32_t hal_prescaler(uint32_t clk, uint32_t rate, uint32_t packet)
{
    return ((((clk / packet) * 10u) / rate) + 5u) / 10u;
}

static uint32_t hal_prescaler_mck(uint32_t clk, uint32_t rate)
{
    return (((((clk / 256u) * 10u) / rate)) + 5u) / 10u;
}

int main(void)
{
    /* The macro agrees with the HAL's arithmetic where the HAL rounds once; the
     * HAL divides the clock first, which can differ by one at a half. */
    static const uint32_t clks[] = {64000000u, 76800000u, 80000000u, 96000000u, 140000000u};
    static const uint32_t rates[] = {8000u, 16000u, 32000u, 44100u, 48000u, 96000u, 192000u};
    for (unsigned c = 0; c < sizeof clks / sizeof clks[0]; c++) {
        for (unsigned r = 0; r < sizeof rates / sizeof rates[0]; r++) {
            uint64_t mine16 = I2S_PRESCALER(clks[c], rates[r], I2S_16, I2S_MASTER_TX);
            uint64_t mine32 = I2S_PRESCALER(clks[c], rates[r], I2S_32, I2S_MASTER_TX);
            uint64_t minemck = I2S_PRESCALER(clks[c], rates[r], I2S_16, I2S_MASTER_TX | I2S_MCLK_OUT);
            uint32_t d16 = hal_prescaler(clks[c], rates[r], 32u);
            uint32_t d32 = hal_prescaler(clks[c], rates[r], 64u);
            uint32_t dm = hal_prescaler_mck(clks[c], rates[r]);
            CHECK(mine16 == d16 || mine16 == d16 + 1u || mine16 + 1u == d16);
            CHECK(mine32 == d32 || mine32 == d32 + 1u || mine32 + 1u == d32);
            CHECK(minemck == dm || minemck == dm + 1u || minemck + 1u == dm);
        }
    }
    CHECK((uint32_t)I2S_WORD(0x12345678) == (FW_I2S_VERSION == 1 ? 0x56781234u : 0x12345678u));
    CHECK(I2S_WORD(I2S_WORD(-5)) == -5);

    /* Exact cases. */
    CHECK(I2S_PRESCALER(76800000u, 48000u, I2S_16, I2S_MASTER_TX) == 50u);
    CHECK(I2S_RATE(76800000u, 48000u, I2S_16, I2S_MASTER_TX) == 48000u);
    CHECK(I2S_PRESCALER(76800000u, 48000u, I2S_32, I2S_MASTER_TX) == 25u);
    CHECK(I2S_PRESCALER(12288000u, 48000u, I2S_16, I2S_MASTER_TX | I2S_MCLK_OUT) == 1u);
    CHECK(I2S_PRESCALER(49152000u, 48000u, I2S_24, I2S_MASTER_TX | I2S_MCLK_OUT) == 4u);
    CHECK(I2S_RATE_OK(76800000u, 48000u, I2S_16, I2S_MASTER_TX));
    CHECK(!I2S_RATE_OK(76800000u, 1000u, I2S_16, I2S_MASTER_TX));  /* divider > 511 */
    CHECK(!I2S_RATE_OK(76800000u, 48000u, I2S_16, I2S_MASTER_TX | I2S_MCLK_OUT)); /* 4 % off */
    CHECK(!I2S_RATE_OK(1000000u, 48000u, I2S_16, I2S_MASTER_TX)); /* divider < 4 */

    /* Registers: master transmitter, Philips, 16 bits, 48 kHz (or what the
     * chip's clock gives within 1 %). */
    i2s_init(STEM, I2S_MASTER_TX, I2S_PHILIPS, I2S_16, 48000u);
    uint32_t n = (uint32_t)I2S_PRESCALER(FW_XCAT(STEM, _CLK_HZ), 48000u, I2S_16, I2S_MASTER_TX);
    CHECK(DIV_OF(REG) == n / 2u && ODD_OF(REG) == ((n & 1u) != 0u) && !MCK_OF(REG));
    CHECK(CFGR(REG) & SPI_I2SCFGR_I2SMOD);
    CHECK(((CFGR(REG) & SPI_I2SCFGR_I2SCFG) >> SPI_I2SCFGR_I2SCFG_Pos) == I2S_MASTER_TX);
    CHECK(!(CFGR(REG) & (SPI_I2SCFGR_I2SSTD | SPI_I2SCFGR_DATLEN | SPI_I2SCFGR_CHLEN | SPI_I2SCFGR_CKPOL)));
    CHECK(!ENABLED(REG));
#ifdef CFG_I2S_PLL_N
    CHECK(pll_starts == 1u); /* i2s_init starts the clock the divider assumes */
#endif

    i2s_init(STEM, I2S_MASTER_RX | I2S_MCLK_OUT | I2S_CK_HIGH, I2S_LSB, I2S_24,
             FW_XCAT(STEM, _CLK_HZ) / 1024u);
    CHECK(MCK_OF(REG) && DIV_OF(REG) == 2u && !ODD_OF(REG));
    CHECK(((CFGR(REG) & SPI_I2SCFGR_I2SCFG) >> SPI_I2SCFGR_I2SCFG_Pos) == I2S_MASTER_RX);
    CHECK(((CFGR(REG) & SPI_I2SCFGR_I2SSTD) >> SPI_I2SCFGR_I2SSTD_Pos) == I2S_LSB);
    CHECK(CFGR(REG) & SPI_I2SCFGR_CKPOL);
    CHECK(CFGR(REG) & SPI_I2SCFGR_DATLEN_0 && !(CFGR(REG) & SPI_I2SCFGR_DATLEN_1));

    /* A target has no divider of its own: the reset value, and the rate is
     * not looked at. */
    i2s_init(STEM, I2S_SLAVE_RX, I2S_MSB, I2S_32, 0u);
    CHECK(DIV_OF(REG) == 2u && !ODD_OF(REG) && !MCK_OF(REG));
    CHECK(((CFGR(REG) & SPI_I2SCFGR_I2SCFG) >> SPI_I2SCFGR_I2SCFG_Pos) == I2S_SLAVE_RX);
    CHECK(CFGR(REG) & SPI_I2SCFGR_DATLEN_1);
    i2s_init(STEM, I2S_SLAVE_TX, I2S_PHILIPS, I2S_16_EXT, 0u);
    CHECK(CFGR(REG) & SPI_I2SCFGR_CHLEN);

    /* Streaming, transmit. */
    static int32_t buf[16];
    i2s_init(STEM, I2S_MASTER_TX, I2S_PHILIPS, I2S_32, FW_XCAT(STEM, _CLK_HZ) / 640u); /* divider 10 */
    CHECK(i2s_start(STEM, buf, 0u, 0u) == FW_ERR_RANGE);
    CHECK(i2s_start(STEM, buf, 16u, DMA_CIRCULAR) == FW_OK);
    CHECK(ENABLED(REG) && TXDMA(REG) && !RXDMA(REG));
#if FW_I2S_VERSION == 1
    CHECK(i2s_remaining(STEM) == 16u); /* two half-words per sample, counted back */
    CHECK(dma_remaining(FW_XCAT(STEM, _TX_DMA)) == 32u);
#else
    CHECK(dma_remaining(FW_XCAT(STEM, _TX_DMA)) == 16u);
#endif
    CHECK(i2s_start(STEM, buf, 1u << 20, 0u) == FW_ERR_RANGE);
#if FW_I2S_VERSION == 1
    HW(REG->SR) = SPI_SR_TXE; /* data register empty, bus idle */
#else
    HW(REG->SR) = SPI_SR_TXC | SPI_SR_SUSP;
#endif
    i2s_stop(STEM);
    CHECK(!ENABLED(REG) && !TXDMA(REG));
#if FW_I2S_VERSION == 2
    CHECK(REG->CR1 & SPI_CR1_CSUSP); /* a master is suspended before SPE drops */
#endif

    /* Streaming, receive; a 16-bit sample is one DMA item. */
    static int16_t half[8];
    i2s_init(STEM, I2S_SLAVE_RX, I2S_PHILIPS, I2S_16, 0u);
    CHECK(i2s_start(STEM, half, 8u, 0u) == FW_OK);
    CHECK(ENABLED(REG) && RXDMA(REG) && !TXDMA(REG));
    CHECK(i2s_remaining(STEM) == 8u && dma_remaining(FW_XCAT(STEM, _RX_DMA)) == 8u);
    i2s_stop(STEM);
    CHECK(!ENABLED(REG) && !RXDMA(REG));
#if FW_I2S_VERSION == 2
    CHECK(!(REG->CR1 & SPI_CR1_CSTART)); /* only a master is started */
#endif
    return 0;
}
#endif
