/* The list for tests/tz_irq.c, given to every file of both images with
 * -include, as config.h would. */
#define CFG_TZ_NS_IRQS_FROM_BUILD
#define CFG_TZ_NS_IRQS(X)                                        \
    X(TIM_TIM3_IRQN) X(UART_USART1_IRQN) X(EXTI13_IRQn) X(SPI_SPI1_IRQN)          \
    X(CHIP_DMA_IRQN(DMA_ROUTE_CTRL(ADC_ADC1_DMA), DMA_ROUTE_CH(ADC_ADC1_DMA)))  \
    X(I2C_I2C1_IRQN) X(I2C_I2C1_ER_IRQN)
