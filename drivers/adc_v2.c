/* adc_v2.c - ADC with CR1/CR2 and no self-calibration (F2, F4). */
#include "adc.h"

enum fw_status adc_setup(ADC_TypeDef *a)
{
    if (a->CR2 & ADC_CR2_ADON) {
        return FW_OK; /* on already, perhaps streaming */
    }
    /* ADCPRE = PCLK2 / 4 keeps the ADC under 36 MHz on every F4. */
    ADC1_COMMON->CCR = (ADC1_COMMON->CCR & ~ADC_CCR_ADCPRE) | ADC_CCR_ADCPRE_0;
    a->CR1 = 0; /* 12 bit */
    a->CR2 = ADC_CR2_ADON;
    fw_delay_us(3u);
    return FW_OK;
}

/* Sampling time and a sequence of one, shared by both ways of converting. */
static void select_channel(ADC_TypeDef *a, unsigned channel)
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
}

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
{
    select_channel(a, channel);
    a->CR2 |= ADC_CR2_SWSTART;
    if (fw_wait_set(&a->SR, ADC_SR_EOC) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    *value = (uint16_t)a->DR;
    return FW_OK;
}

/* Continuous conversions and requests that never stop (DDS). */
#define CFG_STREAM (ADC_CR2_DMA | ADC_CR2_DDS | ADC_CR2_CONT)

enum fw_status adc_dma_start(ADC_TypeDef *a, uint32_t route, unsigned channel, uint16_t *buf,
                             size_t count)
{
    select_channel(a, channel);
    enum fw_status st = dma_start(route, (volatile void *)(uintptr_t)&a->DR, buf, count,
                                  DMA_FROM_PERIPH | DMA_MEM_INC | DMA_CIRCULAR | DMA_16BIT);
    if (st != FW_OK) {
        return st;
    }
    a->CR2 |= CFG_STREAM;
    a->CR2 |= ADC_CR2_SWSTART;
    return FW_OK;
}

enum fw_status adc_dma_stop(ADC_TypeDef *a, uint32_t route)
{
    /* Clearing CONT alone lets the conversion in progress finish, and its EOC
     * would answer the next adc_read(). SR.STRT cannot tell (software clears
     * it, RM0368 11.12.1), but ADON = 0 stops the conversion (RM0368 11.3.1),
     * so switch off, stop the DMA, switch on again and drop the stale flags. */
    a->CR2 &= ~(CFG_STREAM | ADC_CR2_ADON);
    dma_stop(route);
    a->CR2 |= ADC_CR2_ADON;
    fw_delay_us(3u); /* as in adc_setup: the ADC needs tSTAB after ADON */
    a->SR = 0;
    return FW_OK;
}
