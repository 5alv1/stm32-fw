/* adc.h - single software-triggered conversions, 12 bit.
 *
 *   adc_init(ADC_ADC1);
 *   uint16_t raw;
 *   adc_read(ADC1, 4u, &raw);            // channel 4
 *
 * The pin goes in BOARD_PINS as ANALOG; the datasheet gives its channel
 * number. CFG_ADC_SMP (0..7) picks the sampling time: the default is the
 * longest, safe for high-impedance sources. */
#ifndef FW_ADC_H
#define FW_ADC_H

#include "dma.h"
#include "status.h"
#include "tz_periph.h"

#ifndef CFG_ADC_SMP
#define CFG_ADC_SMP 7u
#endif

#define adc_init(inst)                  \
    (FW_CHECK_NS_PERIPH(inst),          \
     FW_XCAT(inst, _CLK_ENABLE)(),      \
     adc_setup(FW_XCAT(inst, _REG)))

/* Converts `channel` over and over into the ring `buf` of `count` uint16_t,
 * until adc_stop_dma(). dma_on_event(<inst>_DMA, ...) reports each half. */
#define adc_start_dma(inst, channel, buf, count) \
    adc_dma_start(FW_XCAT(inst, _REG), FW_XCAT(inst, _DMA), (channel), (buf), (count))
#define adc_stop_dma(inst) adc_dma_stop(FW_XCAT(inst, _REG), FW_XCAT(inst, _DMA))

enum fw_status adc_dma_start(ADC_TypeDef *a, uint32_t route, unsigned channel, uint16_t *buf,
                             size_t count);
enum fw_status adc_dma_stop(ADC_TypeDef *a, uint32_t route);

/* Power up and, where the block can, calibrate. */
enum fw_status adc_setup(ADC_TypeDef *a);
enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value);

#endif
