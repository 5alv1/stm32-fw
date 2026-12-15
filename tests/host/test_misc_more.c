/* Register values the other host tests do not compare exactly: UART baud
 * rounding, ADC channel selection, DMA transfer count. */
#include "adc.h"
#include "dma.h"
#include "sim.h"
#include "uart.h"

/* UART_BRR rounds to nearest: compare with an exact integer reference. */
static uint32_t ref_brr(uint64_t mul, uint64_t clk, uint64_t baud)
{
    uint64_t num = mul * clk;
    uint64_t q = num / baud, r = num % baud;
    return (uint32_t)(r * 2u >= baud ? q + 1u : q);
}

#define BAUD_CASE(inst, baud)                                                           \
    CHECK(UART_BRR(inst, baud) ==                                                       \
          ref_brr(FW_XCAT(inst, _BRR_MUL), FW_XCAT(inst, _CLK_HZ), baud))

static void uart_checks(void)
{
    BAUD_CASE(UART_USART1, 9600u);
    BAUD_CASE(UART_USART1, 57600u);
    BAUD_CASE(UART_USART1, 115200u);
    BAUD_CASE(UART_USART1, 230400u);
    BAUD_CASE(UART_USART1, 460800u);
    BAUD_CASE(UART_USART1, 921600u);
    BAUD_CASE(UART_USART1, 1000000u);
    BAUD_CASE(UART_USART1, 250000u);
    BAUD_CASE(UART_USART1, 38400u);
    /* A divider that is not exact must round, not truncate: pick a baud whose
     * quotient has a fraction above one half. */
    {
        uint64_t clk = UART_USART1_CLK_HZ, mul = UART_USART1_BRR_MUL;
        for (uint64_t baud = 9000u; baud < 12000u; baud += 7u) {
            uint64_t num = mul * clk;
            if (num % baud * 2u > baud) {
                CHECK(ref_brr(mul, clk, baud) == num / baud + 1u);
                break;
            }
        }
    }
    /* What reaches the register. */
    uart_init(UART_USART1, 115200u);
    CHECK(USART1->BRR == ref_brr(UART_USART1_BRR_MUL, UART_USART1_CLK_HZ, 115200u));
    uart_init(UART_USART1, 9600u);
    CHECK(USART1->BRR == ref_brr(UART_USART1_BRR_MUL, UART_USART1_CLK_HZ, 9600u));
#ifdef UART_LPUART1_REG
    uart_init(UART_LPUART1, 115200u);
    CHECK(LPUART1->BRR == ref_brr(UART_LPUART1_BRR_MUL, UART_LPUART1_CLK_HZ, 115200u));
#endif
}

/* Channel selection: every channel 0..15 reaches the register, with its own
 * sampling-time field, and neighbours are untouched. */
static void adc_checks(void)
{
    uint16_t v;
    for (unsigned ch = 0; ch < 16u; ch++) {
#if defined(ADC_CHSELR_CHSEL0) /* v1 */
        HW(ADC1->ISR) = ADC_ISR_EOC;
#ifdef ADC_ISR_CCRDY
        HW(ADC1->ISR) |= ADC_ISR_CCRDY;
#endif
        HW(ADC1->CHSELR) = 0;
        HW(ADC1->SMPR) = 0;
        (void)adc_read(ADC1, ch, &v);
        CHECK(ADC1->CHSELR == 1u << ch);
        CHECK((ADC1->SMPR & 7u) == CFG_ADC_SMP);
#elif defined(ADC_SQR1_SQ1_Pos) /* v3 */
        HW(ADC1->ISR) = ADC_ISR_EOC;
        HW(ADC1->SQR1) = 0xFFFFFFFFu;
        HW(ADC1->SMPR1) = 0;
        HW(ADC1->SMPR2) = 0;
        (void)adc_read(ADC1, ch, &v);
        CHECK(((ADC1->SQR1 & ADC_SQR1_SQ1_Msk) >> ADC_SQR1_SQ1_Pos) == ch);
        CHECK((ADC1->SQR1 & 0xFu) == 0u);
        uint32_t smp = ch < 10u ? ADC1->SMPR1 : ADC1->SMPR2;
        unsigned s = (ch < 10u ? ch : ch - 10u) * 3u;
        CHECK(smp == (uint32_t)CFG_ADC_SMP << s);
        CHECK((ch < 10u ? ADC1->SMPR2 : ADC1->SMPR1) == 0u);
#else /* v2 (F4) */
        HW(ADC1->SR) = ADC_SR_EOC;
        HW(ADC1->SQR3) = 0xFFFFFFFFu;
        HW(ADC1->SMPR1) = 0;
        HW(ADC1->SMPR2) = 0;
        (void)adc_read(ADC1, ch, &v);
        CHECK((ADC1->SQR3 & 0x1Fu) == ch);
        CHECK((ADC1->SQR1 & ADC_SQR1_L) == 0u);
        uint32_t smp = ch < 10u ? ADC1->SMPR2 : ADC1->SMPR1;
        unsigned s = (ch < 10u ? ch : ch - 10u) * 3u;
        CHECK(smp == (uint32_t)CFG_ADC_SMP << s);
        CHECK((ch < 10u ? ADC1->SMPR1 : ADC1->SMPR2) == 0u);
#endif
    }
}

/* The transfer count reaches the controller exactly, for each item size. */
static void dma_checks(void)
{
    static uint32_t mem[16];
    static const uint32_t counts[] = {1u, 2u, 7u, 64u, 255u, 256u, 1000u, 4095u, 16000u};
    static const uint32_t sizes[] = {0u, DMA_16BIT, DMA_32BIT};
    const uint32_t route = UART_USART1_TX_DMA;

    for (unsigned si = 0; si < 3u; si++) {
        for (unsigned ci = 0; ci < sizeof counts / sizeof counts[0]; ci++) {
            CHECK(dma_start(route, (volatile void *)USART1, mem, counts[ci],
                            DMA_TO_PERIPH | DMA_MEM_INC | sizes[si]) == FW_OK);
            CHECK(dma_remaining(route) == counts[ci]);
#if FW_DMA_VERSION == 3
            /* The GPDMA channel would need its idle model to stop: reset it. */
            DMA_Channel_TypeDef *c = CHIP_DMA_CHANNEL(DMA_ROUTE_CTRL(route), DMA_ROUTE_CH(route));
            HW(c->CCR) = 0;
            HW(c->CSR) = DMA_CSR_IDLEF;
#else
            dma_stop(route);
#endif
        }
    }
}

int main(void)
{
    uart_checks();
    adc_checks();
    dma_checks();
    return 0;
}
