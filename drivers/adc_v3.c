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

/* Sampling time and a sequence of one, shared by both ways of converting. */
static void select_channel(ADC_TypeDef *a, unsigned channel)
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
    /* OVR too: while it is set, an overrun from an earlier stream blocks DMA. */
    a->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR;
}

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
{
    select_channel(a, channel);
#ifdef CHIP_ADC_DISCARD_FIRST
    for (unsigned n = 0; n < 2u; n++) /* the second result is the one kept */
#endif
    {
        a->CR |= ADC_CR_ADSTART;
        if (fw_wait_set(&a->ISR, ADC_ISR_EOC) != FW_OK) {
            return FW_ERR_TIMEOUT;
        }
        *value = (uint16_t)a->DR; /* reading DR clears EOC */
    }
    return FW_OK;
}

enum fw_status adc_dma_start(ADC_TypeDef *a, uint32_t route, unsigned channel, uint16_t *buf,
                             size_t count)
{
    select_channel(a, channel);
    enum fw_status st = dma_start(route, (volatile void *)(uintptr_t)&a->DR, buf, count,
                                  DMA_FROM_PERIPH | DMA_MEM_INC | DMA_CIRCULAR | DMA_16BIT);
    if (st != FW_OK) {
        return st;
    }
    ADC_STREAM_ON(a);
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
    ADC_STREAM_OFF(a);
    dma_stop(route);
    return st;
}
