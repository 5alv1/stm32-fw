/* dac.c - the DAC of the G0, L5 and G5 (see dac.h). */
#include "dac.h"
#include "status.h"

/* Channel 2's bits are channel 1's, 16 higher (CR, SR, SWTRIGR). */
#define CH_SHIFT(channel) ((channel) == 1u ? 0u : 16u)

/* ST's G5 header spells the register SWTRGR. */
#ifdef DAC_SWTRGR_SWTRIG1
#define SWTRIGR_REG   SWTRGR
#define SWTRIG1_BIT   DAC_SWTRGR_SWTRIG1
#define SWTRIG2_BIT   DAC_SWTRGR_SWTRIG2
#else
#define SWTRIGR_REG   SWTRIGR
#define SWTRIG1_BIT   DAC_SWTRIGR_SWTRIG1
#define SWTRIG2_BIT   DAC_SWTRIGR_SWTRIG2
#endif

/* CR fields of a trigger. TSEL1[4] (bit 15) exists on the G5; this driver only
 * uses the four low bits but clears it. */
#ifdef DAC_CR_TSEL1_4
#define TRIG_MASK (DAC_CR_TEN1 | DAC_CR_TSEL1 | DAC_CR_TSEL1_4)
#else
#define TRIG_MASK (DAC_CR_TEN1 | DAC_CR_TSEL1)
#endif

void dac_setup(DAC_TypeDef *d, unsigned channel)
{
#ifdef DAC_MCR_HFSEL
    /* The interface needs telling how fast its bus is. */
    d->MCR = (d->MCR & ~DAC_MCR_HFSEL) | CHIP_DAC_HFSEL;
#endif
#ifdef DAC_CR_HFSEL
    /* The same, but in CR (L5). Set before the channel is enabled. */
    d->CR = (d->CR & ~DAC_CR_HFSEL) | CHIP_DAC_CR_HFSEL;
#endif
    d->CR |= channel == 1u ? DAC_CR_EN1 : DAC_CR_EN1 << 16;
    fw_delay_us(10u); /* tWAKEUP */
}

void dac_write(DAC_TypeDef *d, unsigned channel, uint16_t value)
{
    if (value > 4095u) {
        value = 4095u;
    }
    if (channel == 1u) {
        d->DHR12R1 = value;
    }
#ifdef DAC_CR_EN2
    else {
        d->DHR12R2 = value;
    }
#endif
}

/* The trigger fields are written with the channel off, as ST's HAL does when it
 * configures one (HAL_DAC_ConfigChannel); the enable comes back afterwards,
 * with the wake-up time again. */
void dac_set_trigger(DAC_TypeDef *d, unsigned channel, unsigned source)
{
    unsigned shift = CH_SHIFT(channel);
    uint32_t en = DAC_CR_EN1 << shift;
    bool was_on = (d->CR & en) != 0u;
    if (was_on) {
        d->CR &= ~en;
    }
    uint32_t cr = d->CR & ~(TRIG_MASK << shift);
    if (source != DAC_TRIG_NONE) {
        cr |= (DAC_CR_TEN1 | (source << DAC_CR_TSEL1_Pos)) << shift;
    }
    d->CR = cr;
    if (was_on) {
        d->CR = cr | en;
        fw_delay_us(10u); /* tWAKEUP */
    }
}

enum fw_status dac_trigger_now(DAC_TypeDef *d, unsigned channel)
{
    unsigned shift = CH_SHIFT(channel);
    /* TEN = 1 and TSEL = 0 */
    if ((d->CR & (TRIG_MASK << shift)) != (DAC_CR_TEN1 << shift)) {
        return FW_ERR_RANGE;
    }
    /* Write-only bits that clear themselves; SWTRIG2 is bit 1. */
    uint32_t bit = SWTRIG1_BIT;
#ifdef DAC_CR_EN2
    if (channel != 1u) {
        bit = SWTRIG2_BIT;
    }
#endif
    d->SWTRIGR_REG = bit;
    return FW_OK;
}

enum fw_status dac_dma_start(DAC_TypeDef *d, uint32_t route, unsigned channel,
                             const uint16_t *buf, size_t count, unsigned mode)
{
    unsigned shift = CH_SHIFT(channel);
    if (!(d->CR & (DAC_CR_TEN1 << shift))) {
        return FW_ERR_RANGE; /* without a trigger every write would request */
    }
    volatile uint32_t *dhr = &d->DHR12R1;
#ifdef DAC_CR_EN2
    if (channel != 1u) {
        dhr = &d->DHR12R2;
    }
#endif
    d->SR = DAC_SR_DMAUDR1 << shift; /* a flag from before */
    enum fw_status st =
        dma_start(route, dhr, buf, count,
                  DMA_TO_PERIPH | DMA_MEM_INC | DMA_16BIT |
                      (mode == DAC_DMA_CIRCULAR ? DMA_CIRCULAR : 0u));
    if (st != FW_OK) {
        return st;
    }
    /* The channel waits for its request before the DAC may make any. */
    d->CR |= DAC_CR_DMAEN1 << shift;
    return FW_OK;
}

void dac_dma_stop(DAC_TypeDef *d, uint32_t route, unsigned channel)
{
    unsigned shift = CH_SHIFT(channel);
    d->CR &= ~(DAC_CR_DMAEN1 << shift);
    dma_stop(route);
    d->SR = DAC_SR_DMAUDR1 << shift;
}

bool dac_dma_underrun(DAC_TypeDef *d, unsigned channel)
{
    return (d->SR & (DAC_SR_DMAUDR1 << CH_SHIFT(channel))) != 0u;
}
