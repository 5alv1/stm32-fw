/* dac.h - 12-bit analog outputs (L5, G5, G071).
 *
 *   dac_init(DAC_DAC1, 1u);     // channel 1, on PA4
 *   dac_write(DAC1, 1u, 2048u); // half of VDDA
 *
 * Put the pin in BOARD_PINS as ANALOG (PA4 channel 1, PA5 channel 2). The
 * output buffer is on, so the last few tens of millivolts at either end of the
 * range cannot be reached. */
#ifndef FW_DAC_H
#define FW_DAC_H

#include "fw.h"

/* chip.h sets this where there is a DAC. */
#ifndef FW_DAC_VERSION
#define FW_DAC_VERSION 0
#endif

#define dac_init(inst, channel)                                                     \
    do {                                                                            \
        FW_STATIC_ASSERT(FW_DAC_VERSION != 0, "this chip has no DAC");              \
        FW_STATIC_ASSERT((channel) >= 1u && (channel) <= FW_XCAT(inst, _CHANNELS),  \
                         "this DAC has no such channel");                           \
        FW_XCAT(inst, _CLK_ENABLE)();                                               \
        dac_setup(FW_XCAT(inst, _REG), (channel));                                  \
    } while (0)

#if FW_DAC_VERSION
void dac_setup(DAC_TypeDef *d, unsigned channel); /* what dac_init() calls */
/* `value` 0..4095; larger ones are clipped. */
void dac_write(DAC_TypeDef *d, unsigned channel, uint16_t value);
#endif

#endif
