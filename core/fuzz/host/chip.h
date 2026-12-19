/* chip.h of the rehosted "chip": every instance exists, and every clock runs
 * at the board's default speed so that the drivers' compile-time checks behave
 * much as on the target. */
#ifndef FW_CHIP_H
#define FW_CHIP_H

#include "fw_base.h"

#define FW_USART_VERSION 2
#define FW_I2C_VERSION   2
#define FW_USB_VERSION   1
#define FW_RNG_VERSION   1
#define FW_DAC_VERSION   1
#define DAC_DAC1_REG          DAC1
#define DAC_DAC1_CHANNELS     2u
#define DAC_DAC1_CLK_ENABLE() ((void)0)

#define SYSCLK_HZ   BOARD_DEFAULT_SYSCLK_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_HZ     SYSCLK_HZ
#define APB2_HZ     SYSCLK_HZ
#define APB3_HZ     SYSCLK_HZ
#define APB1_TIM_HZ SYSCLK_HZ
#define APB2_TIM_HZ SYSCLK_HZ
#define CHIP_HSI_HZ 16000000u
#define CHIP_LSI_HZ 32000u

#define GPIO_CLK_ENABLE(port_idx) ((void)(port_idx))
#define EXTI_LINE_IRQN(line)      ((IRQn_Type)(line))

#define UART_USART1_REG USART1
#define UART_USART1_CLK_ENABLE() ((void)0)
#define UART_USART1_CLK_HZ SYSCLK_HZ
#define UART_USART1_BRR_MUL 1u
#define UART_USART1_IRQN 20
#define UART_USART1_ISR USART1_IRQHandler

#define UART_USART2_REG USART2
#define UART_USART2_CLK_ENABLE() ((void)0)
#define UART_USART2_CLK_HZ SYSCLK_HZ
#define UART_USART2_BRR_MUL 1u
#define UART_USART2_IRQN 21
#define UART_USART2_ISR USART2_IRQHandler

#define UART_USART3_REG USART3
#define UART_USART3_CLK_ENABLE() ((void)0)
#define UART_USART3_CLK_HZ SYSCLK_HZ
#define UART_USART3_BRR_MUL 1u
#define UART_USART3_IRQN 22
#define UART_USART3_ISR USART3_IRQHandler

#define UART_LPUART1_REG LPUART1
#define UART_LPUART1_CLK_ENABLE() ((void)0)
#define UART_LPUART1_CLK_HZ SYSCLK_HZ
#define UART_LPUART1_BRR_MUL 256u
#define UART_LPUART1_IRQN 23
#define UART_LPUART1_ISR LPUART1_IRQHandler

#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2) X(UART_USART3) X(UART_LPUART1)

/* DMA routes: any distinct values do. */
#define UART_USART1_TX_DMA DMA_ROUTE(1, 1, 0)
#define UART_USART1_RX_DMA DMA_ROUTE(1, 2, 0)
#define UART_USART2_TX_DMA DMA_ROUTE(1, 3, 0)
#define UART_USART2_RX_DMA DMA_ROUTE(1, 4, 0)
#define UART_USART3_TX_DMA DMA_ROUTE(1, 5, 0)
#define UART_USART3_RX_DMA DMA_ROUTE(1, 6, 0)
#define UART_LPUART1_TX_DMA DMA_ROUTE(1, 7, 0)
#define UART_LPUART1_RX_DMA DMA_ROUTE(1, 8, 0)
#define SPI_SPI1_TX_DMA DMA_ROUTE(2, 1, 0)
#define SPI_SPI1_RX_DMA DMA_ROUTE(2, 2, 0)
#define SPI_SPI2_TX_DMA DMA_ROUTE(2, 3, 0)
#define SPI_SPI2_RX_DMA DMA_ROUTE(2, 4, 0)
#define ADC_ADC1_DMA DMA_ROUTE(2, 5, 0)

#define SPI_SPI1_REG SPI1
#define SPI_SPI1_CLK_ENABLE() ((void)0)
#define SPI_SPI1_CLK_HZ SYSCLK_HZ

#define SPI_SPI2_REG SPI2
#define SPI_SPI2_CLK_ENABLE() ((void)0)
#define SPI_SPI2_CLK_HZ SYSCLK_HZ

#define I2C_VECTORS(X) X(I2C_I2C1) X(I2C_I2C2)
#define SPI_SPI1_IRQN 25
#define SPI_SPI2_IRQN 26

/* The SPI's I2S mode (include/i2s.h). */
#define CHIP_HAS_I2S 1
#define I2S_I2S1_REG SPI1
#define I2S_I2S1_CLK_ENABLE() ((void)0)
#define I2S_I2S1_CLK_HZ SYSCLK_HZ
#define I2S_I2S1_TX_DMA SPI_SPI1_TX_DMA
#define I2S_I2S1_RX_DMA SPI_SPI1_RX_DMA

#define I2C_I2C1_REG I2C1
#define I2C_I2C1_CLK_ENABLE() ((void)0)
#define I2C_I2C1_CLK_HZ SYSCLK_HZ
#define I2C_I2C1_IRQN (30 + 1)
#define I2C_I2C1_ISR I2C1_IRQHandler
#define I2C_I2C1_ER_IRQN (30 + 1)
#define I2C_I2C1_TX_DMA 0u /* a route is only passed on, never used */
#define I2C_I2C1_RX_DMA 0u

#define I2C_I2C2_REG I2C2
#define I2C_I2C2_CLK_ENABLE() ((void)0)
#define I2C_I2C2_CLK_HZ SYSCLK_HZ
#define I2C_I2C2_IRQN (30 + 2)
#define I2C_I2C2_ISR I2C2_IRQHandler
#define I2C_I2C2_ER_IRQN (30 + 2)
#define I2C_I2C2_TX_DMA 0u /* a route is only passed on, never used */
#define I2C_I2C2_RX_DMA 0u

#define ADC_ADC1_REG ADC1
#define ADC_ADC1_CLK_ENABLE() ((void)0)
#define ADC_ADC1_CLK_HZ SYSCLK_HZ

#define TIM_TIM1_REG TIM1
#define TIM_TIM1_CLK_ENABLE() ((void)0)
#define TIM_TIM1_CLK_HZ SYSCLK_HZ
#define TIM_TIM1_IRQN 24
#define TIM_TIM1_ISR TIM1_IRQHandler

#define TIM_TIM2_REG TIM2
#define TIM_TIM2_CLK_ENABLE() ((void)0)
#define TIM_TIM2_CLK_HZ SYSCLK_HZ
#define TIM_TIM2_IRQN 25
#define TIM_TIM2_ISR TIM2_IRQHandler

#define TIM_TIM3_REG TIM3
#define TIM_TIM3_CLK_ENABLE() ((void)0)
#define TIM_TIM3_CLK_HZ SYSCLK_HZ
#define TIM_TIM3_IRQN 26
#define TIM_TIM3_ISR TIM3_IRQHandler

#define TIM_TIM6_REG TIM6
#define TIM_TIM6_CLK_ENABLE() ((void)0)
#define TIM_TIM6_CLK_HZ SYSCLK_HZ
#define TIM_TIM6_IRQN 27
#define TIM_TIM6_ISR TIM6_IRQHandler

#define TIM_TIM14_REG TIM14
#define TIM_TIM14_CLK_ENABLE() ((void)0)
#define TIM_TIM14_CLK_HZ SYSCLK_HZ
#define TIM_TIM14_IRQN 28
#define TIM_TIM14_ISR TIM14_IRQHandler

#define TIM_TIM16_REG TIM16
#define TIM_TIM16_CLK_ENABLE() ((void)0)
#define TIM_TIM16_CLK_HZ SYSCLK_HZ
#define TIM_TIM16_IRQN 29
#define TIM_TIM16_ISR TIM16_IRQHandler

#define CHIP_WAKEUP_PINS 0xFFu
#define CHIP_FLASH_WRITE_SIZE 8u

#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM2) X(TIM_TIM3) X(TIM_TIM6) X(TIM_TIM14) X(TIM_TIM16)

#endif
