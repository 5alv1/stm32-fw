/* dac.h - 12-bit analog outputs (L5, G5, G071).
 *
 *   dac_init(DAC_DAC1, 1u);     // channel 1, on PA4
 *   dac_write(DAC1, 1u, 2048u); // half of VDDA
 *
 * Put the pin in BOARD_PINS as ANALOG (PA4 channel 1, PA5 channel 2). The
 * output buffer is on, so the last few tens of millivolts at either end of the
 * range cannot be reached.
 *
 * Triggered output: the value written is held until a trigger, then appears.
 *
 *   dac_trigger(DAC_DAC1, 1u, DAC_TRIG_SOFTWARE);
 *   dac_write(DAC1, 1u, 100u);
 *   dac_trigger_now(DAC1, 1u);          // the output changes now
 *
 * Waveforms from memory by DMA, one sample per timer update:
 *
 *   static const uint16_t wave[64] = { ... };     // 12 bit, right aligned
 *   dac_trigger(DAC_DAC1, 1u, DAC_TRIG_TIM_TIM6); // chip.h lists the timers
 *   timer_trigger_start(TIM_TIM6, 64u * 1000u);   // 1 kHz wave
 *   dac_start_dma(DAC_DAC1, 1, wave, 64u, DAC_DMA_CIRCULAR);
 *   ...
 *   dac_stop_dma(DAC_DAC1, 1);
 *
 * dac_start_dma() takes the channel as a bare 1 or 2 (it is pasted into the
 * route's name, DAC_DAC1_CH1_DMA, a CFG_DMA_USES entry as DAC_DAC1_CH1). */
#ifndef FW_DAC_H
#define FW_DAC_H

#include "dma.h"
#include "fw.h"
#include "tz_periph.h"

/* chip.h sets this where there is a DAC. */
#ifndef FW_DAC_VERSION
#define FW_DAC_VERSION 0
#endif

/* Trigger sources, CR.TSEL codes (ST: LL_DAC_TRIG_*). The timers are
 * DAC_TRIG_TIM_<timer stem> in chip.h, only those that the chip's DAC has. */
#define DAC_TRIG_SOFTWARE 0u
#define DAC_TRIG_NONE     0xFFu /* a conversion at every write */

/* dac_start_dma() modes */
#define DAC_DMA_ONCE     0u
#define DAC_DMA_CIRCULAR 1u

#define dac_init(inst, channel)                                                     \
    do {                                                                            \
        FW_STATIC_ASSERT(FW_DAC_VERSION != 0, "this chip has no DAC");              \
        FW_STATIC_ASSERT((channel) >= 1u && (channel) <= FW_XCAT(inst, _CHANNELS),  \
                         "this DAC has no such channel");                           \
        FW_CHECK_NS_PERIPH(inst);                                                  \
        FW_XCAT(inst, _CLK_ENABLE)();                                               \
        dac_setup(FW_XCAT(inst, _REG), (channel));                                  \
    } while (0)

/* After dac_init(). `source`: DAC_TRIG_NONE, DAC_TRIG_SOFTWARE, DAC_TRIG_TIM_*
 * or a TSEL code below 16. The channel is switched off for a moment. */
#define dac_trigger(inst, channel, source)                                          \
    do {                                                                            \
        FW_STATIC_ASSERT((channel) >= 1u && (channel) <= FW_XCAT(inst, _CHANNELS),  \
                         "this DAC has no such channel");                           \
        FW_STATIC_ASSERT((source) == DAC_TRIG_NONE || (source) < 16u,               \
                         "DAC trigger code is a 4-bit TSEL value");                 \
        dac_set_trigger(FW_XCAT(inst, _REG), (channel), (source));                  \
    } while (0)

/* Needs the DAC's route: CFG_DMA_USES X(DAC_DAC1_CH1), or chip.h's default. */
#define dac_start_dma(inst, channel, buf, count, mode)                              \
    dac_dma_start(FW_XCAT(inst, _REG), FW_XCAT(FW_XCAT(FW_XCAT(inst, _CH), channel), _DMA),  \
                  (unsigned)(channel), (buf), (count), (mode))
#define dac_stop_dma(inst, channel)                                                 \
    dac_dma_stop(FW_XCAT(inst, _REG), FW_XCAT(FW_XCAT(FW_XCAT(inst, _CH), channel), _DMA),   \
                 (unsigned)(channel))

#if FW_DAC_VERSION
void dac_setup(DAC_TypeDef *d, unsigned channel); /* what dac_init() calls */
/* `value` 0..4095; larger ones are clipped. With a trigger set, the output
 * follows at the next trigger. */
void dac_write(DAC_TypeDef *d, unsigned channel, uint16_t value);
void dac_set_trigger(DAC_TypeDef *d, unsigned channel, unsigned source);
/* Software trigger. FW_ERR_RANGE unless the channel's trigger is DAC_TRIG_SOFTWARE. */
enum fw_status dac_trigger_now(DAC_TypeDef *d, unsigned channel);
/* `count` samples (at most 65535), 12 bit right aligned, one per trigger.
 * FW_ERR_RANGE when the channel has no trigger. */
enum fw_status dac_dma_start(DAC_TypeDef *d, uint32_t route, unsigned channel,
                             const uint16_t *buf, size_t count, unsigned mode);
void dac_dma_stop(DAC_TypeDef *d, uint32_t route, unsigned channel);
/* True if a trigger came before the DMA had the next sample: the DAC stops
 * asking, so stop and start again (dac_dma_stop() clears the flag). */
bool dac_dma_underrun(DAC_TypeDef *d, unsigned channel);
#endif

#endif
