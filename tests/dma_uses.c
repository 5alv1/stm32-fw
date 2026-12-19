/* Built by tools/selfcheck.sh, once per CASE: CFG_DMA_USES lists that the
 * build must accept or refuse. The list replaces the application's. */
#include "fw.h"

#ifndef CASE
#define CASE 0 /* what an editor sees */
#endif

#undef CFG_DMA_USES
#if CASE == 0
#define CFG_DMA_USES(X) X(UART_USART1_TX) X(UART_USART1_RX)
#elif CASE == 1 /* a route that is not listed */
#define CFG_DMA_USES(X) X(UART_USART1_TX)
#elif CASE == 2 /* one channel on F0, free to choose on G0, L5 and G5 */
#define CFG_DMA_USES(X) X(UART_USART1_TX) X(SPI_SPI1_RX)
#elif CASE == 3 /* one stream on F4 */
#define CFG_DMA_USES(X) X(UART_USART1_TX) X(UART_USART6_TX)
#elif CASE == 5 /* the DAC's request, with a UART's */
#define CFG_DMA_USES(X) X(DAC_DAC1_CH1) X(UART_USART1_TX)
#elif CASE == 6 /* I2C1 by DMA: fits everywhere */
#define CFG_DMA_USES(X) X(I2C_I2C1_TX) X(I2C_I2C1_RX)
#elif CASE == 7 /* F0: I2C1 TX is channel 2, the same as USART1 TX */
#define CFG_DMA_USES(X) X(UART_USART1_TX) X(I2C_I2C1_TX)
#else /* nine transfers, seven channels on G071 */
#define CFG_DMA_USES(X)                                                  \
    X(UART_USART1_TX) X(UART_USART1_RX) X(UART_USART2_TX)                \
    X(UART_USART2_RX) X(SPI_SPI1_TX) X(SPI_SPI1_RX) X(SPI_SPI2_TX)       \
    X(SPI_SPI2_RX) X(ADC_ADC1)
#endif

#include "dma.h"

int main(void)
{
#if CASE == 5
    return (int)dma_remaining(DAC_DAC1_CH1_DMA) + (int)dma_remaining(UART_USART1_TX_DMA);
#elif CASE == 1
    return (int)dma_remaining(UART_USART1_RX_DMA);
#elif CASE == 6
    return (int)(dma_remaining(I2C_I2C1_TX_DMA) + dma_remaining(I2C_I2C1_RX_DMA));
#elif CASE == 7
    return (int)(dma_remaining(UART_USART1_TX_DMA) + dma_remaining(I2C_I2C1_TX_DMA));
#else
    return (int)dma_remaining(UART_USART1_TX_DMA);
#endif
}
