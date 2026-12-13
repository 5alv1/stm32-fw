/* CFG_DMA_USES: the channels a list gets, and that the drivers use them. */
#include "fw.h"

#undef CFG_DMA_USES
#undef FW_DMA_IGNORE_USES
#define CFG_DMA_USES(X) X(ADC_ADC1) X(UART_USART1_RX) X(UART_USART1_TX)

#include "sim.h"
#include "uart.h"

#ifdef CHIP_DMA_COUNT
/* In chip.h's order, not the list's. */
#define NTH(k) (CHIP_DMA_AUTO_CTRL(k) << 8 | CHIP_DMA_AUTO_CH(k))
#define AT(r)  (DMA_ROUTE_CTRL(r) << 8 | DMA_ROUTE_CH(r))
_Static_assert(AT(UART_USART1_TX_DMA) == NTH(0u), "first channel");
_Static_assert(AT(UART_USART1_RX_DMA) == NTH(1u), "second channel");
_Static_assert(AT(ADC_ADC1_DMA) == NTH(2u), "third channel");
#endif

int main(void)
{
    static const uint8_t data[5];

    CHECK(uart_write_dma(UART_USART1, data, sizeof data) == FW_OK);
    CHECK(dma_remaining(UART_USART1_TX_DMA) == sizeof data);
#ifdef DMAMUX1_Channel0
    CHECK((DMAMUX1_Channel0 + (DMA_ROUTE_CTRL(UART_USART1_TX_DMA) - 1u) * 8u +
           DMA_ROUTE_CH(UART_USART1_TX_DMA) - 1u)->CCR == DMA_ROUTE_REQ(UART_USART1_TX_DMA));
#endif
    return 0;
}
