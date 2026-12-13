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

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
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
    a->ISR = ADC_ISR_EOC | ADC_ISR_EOS;
    a->CR |= ADC_CR_ADSTART;
    if (fw_wait_set(&a->ISR, ADC_ISR_EOC) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    *value = (uint16_t)a->DR;
    return FW_OK;
}
