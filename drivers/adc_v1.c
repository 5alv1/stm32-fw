/* adc_v1.c - ADC with a CHSELR channel bitmap (F0, G0, L0). */
#include "adc.h"

enum fw_status adc_setup(ADC_TypeDef *a)
{
    if (a->CR & ADC_CR_ADEN) {
        return FW_OK;
    }
    a->CFGR2 = ADC_CFGR2_CKMODE_1; /* synchronous clock, PCLK / 4 */
#ifdef ADC_CR_ADVREGEN
    a->CR = ADC_CR_ADVREGEN;
    fw_delay_us(20u);
#endif
    a->CR |= ADC_CR_ADCAL;
    if (fw_wait_clear(&a->CR, ADC_CR_ADCAL) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    fw_delay_us(1u); /* a few ADC clocks must pass before ADEN */
    a->ISR = ADC_ISR_ADRDY;
    a->CR |= ADC_CR_ADEN;
    return fw_wait_set(&a->ISR, ADC_ISR_ADRDY);
}

/* Sampling time and channel selection, shared by both ways of converting. */
static void select_channel(ADC_TypeDef *a, unsigned channel)
{
    a->SMPR = CFG_ADC_SMP; /* SMP1 field */
#ifdef ADC_ISR_CCRDY
    a->ISR = ADC_ISR_CCRDY;
#endif
    a->CHSELR = 1u << channel;
#ifdef ADC_ISR_CCRDY
    /* CCRDY is not raised when the selection does not change. */
    for (uint32_t n = 0; n < 1000u && !(a->ISR & ADC_ISR_CCRDY); n++) {
    }
#endif
    /* OVR too: while it is set, an overrun from an earlier stream blocks DMA. */
    a->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR;
}

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
{
    select_channel(a, channel);
    a->CR |= ADC_CR_ADSTART;
    if (fw_wait_set(&a->ISR, ADC_ISR_EOC) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    *value = (uint16_t)a->DR;
    return FW_OK;
}

/* Continuous conversions, requests that never stop, newest value wins. */
#define CFG_STREAM (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG | ADC_CFGR1_CONT | ADC_CFGR1_OVRMOD)

enum fw_status adc_dma_start(ADC_TypeDef *a, uint32_t route, unsigned channel, uint16_t *buf,
                             size_t count)
{
    select_channel(a, channel);
    enum fw_status st = dma_start(route, (volatile void *)(uintptr_t)&a->DR, buf, count,
                                  DMA_FROM_PERIPH | DMA_MEM_INC | DMA_CIRCULAR | DMA_16BIT);
    if (st != FW_OK) {
        return st;
    }
    a->CFGR1 |= CFG_STREAM;
    a->CR |= ADC_CR_ADSTART;
    return FW_OK;
}

enum fw_status adc_dma_stop(ADC_TypeDef *a, uint32_t route)
{
    enum fw_status st = FW_OK;
    if (a->CR & ADC_CR_ADSTART) {
        a->CR |= ADC_CR_ADSTP;
        st = fw_wait_clear(&a->CR, ADC_CR_ADSTP);
    }
    a->CFGR1 &= ~CFG_STREAM;
    dma_stop(route);
    return st;
}
