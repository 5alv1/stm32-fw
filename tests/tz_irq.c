/* tz_irq.c - calls that enable an interrupt in a TrustZone non-secure image
 * (include/tz_irq.h). selfcheck builds each CASE: with no CFG_TZ_NS_IRQS it
 * must be refused, and with tz_irq_list.h it must build. Build test only. */
#include <stddef.h>

#ifdef SOURCE_LIST /* must be refused: the secure image would not see it */
#define CFG_TZ_NS_IRQS(X) X(TIM3_IRQn)
#endif

#include "dma.h"
#include "gpio_irq.h"
#include "i2c.h"
#include "spi.h"
#include "timer.h"
#include "uart.h"

#ifndef CASE /* editors */
#define CASE 0
#endif

#if CASE == 4
static void on_dma(uint32_t ev)
{
    (void)ev;
}
#endif

#if CASE == 7
static void on_target(I2C_TypeDef *i2c, enum i2c_target_event ev, size_t n)
{
    (void)i2c, (void)ev, (void)n;
}
#endif

int main(void)
{
#if CASE == 1
    timer_start(TIM_TIM3, 1000u, 1u);
#elif CASE == 2
    gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 1u);
#elif CASE == 3
    static uint8_t rx[16];
    uart_rx_start(UART_USART1, rx, 1u);
#elif CASE == 4
    dma_on_event(ADC_ADC1_DMA, 1u, on_dma);
#elif CASE == 5 /* NULL goes back to polling: allowed without the list */
    dma_on_event(ADC_ADC1_DMA, 1u, NULL);
#elif CASE == 6
    i2c_irq_enable(I2C_I2C1, 1u);
#elif CASE == 7
    i2c_target_listen(I2C_I2C1, 0x42, on_target, 1u);
#elif CASE == 8
    spi_irq_enable(SPI_SPI1, 1u);
#endif
    for (;;) {
    }
}
