/* chip/stm32g5/chip.h - STM32G5 family facts.
 *
 * STATUS: HSI only. The G5 comes out of reset on HSI at 64 MHz (RCC_CR reset
 * value 0x23: HSIDIV = /1), with flash wait states that are safe for that
 * speed. PLL1 (up to 280 MHz) needs the flash latency / voltage scaling
 * table from the reference manual, which is not in the headers, so it is
 * rejected at compile time for now. See CLAUDE.md, "Next steps".
 */
#ifndef FW_CHIP_H
#define FW_CHIP_H

/* Normally reached through fw.h; including it here as well lets an editor
 * open this header on its own with config.h and board.h in scope. */
#include "fw_base.h"
#include "clock_util.h"

#define FW_USART_VERSION 2
#define CHIP_HSI_HZ      64000000u
#define CHIP_RESET_HZ    CHIP_HSI_HZ

#if CFG_CLK_SRC != CLK_SRC_HSI || CFG_SYSCLK_HZ != CHIP_HSI_HZ
#error "STM32G5: only CFG_CLK_SRC=CLK_SRC_HSI at 64 MHz is implemented (PLL1 is a TODO)"
#endif

#define SYSCLK_HZ   CHIP_HSI_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_DIV    1u
#define APB2_DIV    1u
#define APB3_DIV    1u
#define APB1_HZ     HCLK_HZ
#define APB2_HZ     HCLK_HZ
#define APB3_HZ     HCLK_HZ
#define APB1_TIM_HZ APB1_HZ
#define APB2_TIM_HZ APB2_HZ

/* -------------------------------------------------------- clock enables -- */
/* GPIO enables start at bit 9 of AHB4ENR on G5 (GPIOAEN_Pos = 9). */
#define GPIO_CLK_ENABLE(port_idx)                                      \
    do {                                                               \
        RCC->AHB4ENR |= 1u << (RCC_AHB4ENR_GPIOAEN_Pos + (port_idx));  \
        (void)RCC->AHB4ENR;                                            \
    } while (0)

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG          USART1
#define UART_USART1_CLK_ENABLE() (RCC->APB2ENR |= RCC_APB2ENR_USART1EN)
#define UART_USART1_CLK_HZ       APB2_HZ
#define UART_USART1_IRQN         USART1_IRQn
#define UART_USART1_ISR          USART1_IRQHandler
#define UART_USART1_BRR_MUL      1u

#define UART_USART2_REG          USART2
#define UART_USART2_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_USART2EN)
#define UART_USART2_CLK_HZ       APB1_HZ
#define UART_USART2_IRQN         USART2_IRQn
#define UART_USART2_ISR          USART2_IRQHandler
#define UART_USART2_BRR_MUL      1u

/* LPUART1 sits on APB3; its kernel clock defaults to PCLK3 (LPUART1SEL = 0). */
#define UART_LPUART1_REG          LPUART1
#define UART_LPUART1_CLK_ENABLE() (RCC->APB3ENR |= RCC_APB3ENR_LPUART1EN)
#define UART_LPUART1_CLK_HZ       APB3_HZ
#define UART_LPUART1_IRQN         LPUART1_IRQn
#define UART_LPUART1_ISR          LPUART1_IRQHandler
#define UART_LPUART1_BRR_MUL      256u

#endif
