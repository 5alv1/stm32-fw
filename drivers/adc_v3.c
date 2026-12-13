/* adc_v3.c - ADC with deep power down and SQRx sequencer (L4, L5, G4, G5).
 * Clock selection and channel preselection differ per family: chip.h provides
 * ADC_CLOCK_SETUP() and ADC_PRESELECT(). */
#include "adc.h"

enum fw_status adc_setup(ADC_TypeDef *a)
{
    if (a->CR & ADC_CR_ADEN) {
        return FW_OK;
    }
    ADC_CLOCK_SETUP();
    a->CR &= ~ADC_CR_DEEPPWD;
    a->CR |= ADC_CR_ADVREGEN;
    fw_delay_us(20u); /* regulator start-up */
#ifdef ADC_ISR_LDORDY
    if (fw_wait_set(&a->ISR, ADC_ISR_LDORDY) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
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
    if (channel < 10u) {
        unsigned s = channel * 3u;
        a->SMPR1 = (a->SMPR1 & ~(7u << s)) | ((uint32_t)CFG_ADC_SMP << s);
    } else {
        unsigned s = (channel - 10u) * 3u;
        a->SMPR2 = (a->SMPR2 & ~(7u << s)) | ((uint32_t)CFG_ADC_SMP << s);
    }
    ADC_PRESELECT(a, channel);
    a->SQR1 = (uint32_t)channel << ADC_SQR1_SQ1_Pos; /* L = 0: one conversion */
    a->ISR = ADC_ISR_EOC | ADC_ISR_EOS;
    a->CR |= ADC_CR_ADSTART;
    if (fw_wait_set(&a->ISR, ADC_ISR_EOC) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    *value = (uint16_t)a->DR;
    return FW_OK;
}
