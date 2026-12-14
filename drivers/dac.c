/* dac.c - the DAC of the G0, L5 and G5 (see dac.h). */
#include "dac.h"
#include "status.h"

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
