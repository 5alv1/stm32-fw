/* adc_v2.c - ADC with CR1/CR2 and no self-calibration (F2, F4). */
#include "adc.h"

enum fw_status adc_setup(ADC_TypeDef *a)
{
    /* ADCPRE = PCLK2 / 4 keeps the ADC under 36 MHz on every F4. */
    ADC1_COMMON->CCR = (ADC1_COMMON->CCR & ~ADC_CCR_ADCPRE) | ADC_CCR_ADCPRE_0;
    a->CR1 = 0; /* 12 bit */
    a->CR2 = ADC_CR2_ADON;
    fw_delay_us(3u);
    return FW_OK;
}

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
{
    if (channel < 10u) {
        unsigned s = channel * 3u;
        a->SMPR2 = (a->SMPR2 & ~(7u << s)) | ((uint32_t)CFG_ADC_SMP << s);
    } else {
        unsigned s = (channel - 10u) * 3u;
        a->SMPR1 = (a->SMPR1 & ~(7u << s)) | ((uint32_t)CFG_ADC_SMP << s);
    }
    a->SQR1 = 0; /* sequence of one */
    a->SQR3 = channel;
    a->SR = 0;
    a->CR2 |= ADC_CR2_SWSTART;
    if (fw_wait_set(&a->SR, ADC_SR_EOC) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    *value = (uint16_t)a->DR;
    return FW_OK;
}
