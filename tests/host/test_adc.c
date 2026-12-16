/* ADC power-up and channel selection (drivers/adc_v1.c, adc_v3.c). Memory has
 * no write-one-to-clear, so sim_hw() decides the flags every time a driver
 * waits (millis()). */
#include "sim.h"
#include "adc.h"

#if defined(ADC_CR_ADCAL) && (defined(ADC_CR_DEEPPWD) || defined(ADC_CHSELR_CHSEL0))

static uint32_t drop;     /* clocks after ADCAL in which a set ADEN is lost */
static uint32_t aden_set; /* times ADEN went from 0 to 1 */
static bool prev_aden;
#ifdef ADC_ISR_CCRDY
static bool stuck_ccrdy; /* the channel configuration never completes */
static uint32_t seen_sel;
#endif
static bool calibrating = true;
static uint32_t conversions;

static void hw(void)
{
    if (ADC1->CR & ADC_CR_ADCAL) {
        HW(ADC1->CR) &= ~ADC_CR_ADCAL; /* calibration done */
        drop = 3u;
        return;
    }
#ifdef ADC_ISR_LDORDY
    HW(ADC1->ISR) |= ADC_ISR_LDORDY;
#endif
    bool aden = ADC1->CR & ADC_CR_ADEN;
    if (aden && !prev_aden) {
        aden_set++;
    }
    if (aden && drop) {
        drop--;
        HW(ADC1->CR) &= ~ADC_CR_ADEN; /* ST: ADEN dropped by the calibration logic */
        aden = false;
    }
    prev_aden = aden;
    if (calibrating) {
        /* ADRDY follows a stable ADEN; a stale write of 1 to the flag (which
         * memory keeps) must not count. */
        if (aden) {
            HW(ADC1->ISR) |= ADC_ISR_ADRDY;
        } else {
            HW(ADC1->ISR) &= ~ADC_ISR_ADRDY;
        }
    }
#ifdef ADC_ISR_CCRDY
    HW(ADC1->ISR) &= ~ADC_ISR_CCRDY;
    if (ADC1->CHSELR != seen_sel && !stuck_ccrdy) {
        HW(ADC1->ISR) |= ADC_ISR_CCRDY; /* only a changed selection raises it */
        seen_sel = ADC1->CHSELR;
    }
#endif
    if (ADC1->CR & ADC_CR_ADSTART) {
        HW(ADC1->CR) &= ~ADC_CR_ADSTART;
        HW(ADC1->ISR) |= ADC_ISR_EOC;
#ifdef CHIP_ADC_DISCARD_FIRST
        HW(ADC1->DR) = conversions & 1u ? 0x123u : 0xBADu; /* the first of each pair is wrong */
#else
        HW(ADC1->DR) = 0x123u;
#endif
        conversions++;
    }
}

int main(void)
{
    uint16_t v = 0;
    sim_hw = hw;

    /* ADEN is lost three times right after calibration: set it again. */
    CHECK(adc_setup(ADC1) == FW_OK);
    CHECK(aden_set == 4u);
    CHECK(ADC1->ISR & ADC_ISR_ADRDY);
    CHECK(ADC1->CR & ADC_CR_ADEN);
    calibrating = false;

    CHECK(adc_read(ADC1, 3u, &v) == FW_OK && v == 0x123u);
#ifdef CHIP_ADC_DISCARD_FIRST
    CHECK(conversions == 2u);
#else
    CHECK(conversions == 1u);
#endif
#ifdef ADC_ISR_CCRDY
    /* The same channel again writes nothing and waits for nothing. */
    HW(ADC1->ISR) = 0;
    v = 0;
    CHECK(adc_read(ADC1, 3u, &v) == FW_OK && v == 0x123u);
    CHECK(ADC1->CHSELR == 1u << 3);
    /* A new one waits for CCRDY; if it never comes the read fails and ADSTART
     * is not written. */
    stuck_ccrdy = true;
    HW(ADC1->CR) = ADC_CR_ADEN;
    CHECK(adc_read(ADC1, 5u, &v) == FW_ERR_TIMEOUT);
    CHECK(!(ADC1->CR & ADC_CR_ADSTART));
#endif
    return 0;
}

#else
int main(void)
{
    return 0;
}
#endif
