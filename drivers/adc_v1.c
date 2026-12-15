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
    /* ADEN set within 4 ADC clocks of ADCAL clearing is silently dropped (ST's
     * HAL, "ADC_Enable"): set it again until ADRDY. Not while it is set, the
     * hardware does not accept a second write. */
    uint32_t start = millis();
    a->CR |= ADC_CR_ADEN;
    while (!(a->ISR & ADC_ISR_ADRDY)) {
        if (!(a->CR & ADC_CR_ADEN)) {
            a->CR |= ADC_CR_ADEN;
        }
        if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}

/* Sampling time and channel selection, shared by both ways of converting. */
static enum fw_status select_channel(ADC_TypeDef *a, unsigned channel)
{
    uint32_t sel = 1u << channel;
    a->SMPR = CFG_ADC_SMP; /* SMP1 field */
#ifdef ADC_ISR_CCRDY
    /* RM0444 (ADC_CR.ADSTART, ADC_ISR.CCRDY): after a write to CHSELR, ADSTART is ignored until CCRDY is
     * raised. Nothing is written when the selection stays, so nothing is waited
     * for (the manual does not say the flag rises for a write that changes
     * nothing). */
    if (a->CHSELR != sel) {
        a->ISR = ADC_ISR_CCRDY; /* cleared before a new configuration */
        a->CHSELR = sel;
        if (fw_wait_set(&a->ISR, ADC_ISR_CCRDY) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        a->ISR = ADC_ISR_CCRDY;
    }
#else
    a->CHSELR = sel;
#endif
    /* OVR too: while it is set, an overrun from an earlier stream blocks DMA. */
    a->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR;
    return FW_OK;
}

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
{
    if (select_channel(a, channel) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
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
    enum fw_status st = select_channel(a, channel);
    if (st != FW_OK) {
        return st;
    }
    st = dma_start(route, (volatile void *)(uintptr_t)&a->DR, buf, count,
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
