/* chip/stm32f0/chip.h - STM32F0 family facts and clock-tree derivation.
 *
 * The F0 PLL is a plain multiplier (x2..x16) fed by HSI/2 or HSE/PREDIV.
 * Single APB bus, 48 MHz maximum, one flash wait state above 24 MHz.
 * Inputs: CFG_CLK_SRC, CFG_SYSCLK_HZ, BOARD_HSE_HZ, BOARD_HSE_BYPASS.
 * Optional override: CFG_PLL_PREDIV (HSE only).
 */
#ifndef FW_CHIP_H
#define FW_CHIP_H

/* Normally reached through fw.h; including it here as well lets an editor
 * open this header on its own with config.h and board.h in scope. */
#include "fw_base.h"
#include "clock_util.h"

#define FW_USART_VERSION 2
#define CHIP_RESET_HZ    8000000u /* HSI */
#define CHIP_HSI_HZ      8000000u
#define CHIP_SYSCLK_MAX  48000000u
#define CHIP_APB_MAX     48000000u

/* ----------------------------------------------------------- clock tree -- */
#if CFG_CLK_SRC == CLK_SRC_HSE
#define CLK_SRC_HZ BOARD_HSE_HZ
#ifndef CFG_PLL_PREDIV
#define CFG_PLL_PREDIV 1u
#endif
#define CLK_PLL_IN_HZ (BOARD_HSE_HZ / CFG_PLL_PREDIV)
#elif CFG_CLK_SRC == CLK_SRC_HSI
#define CLK_SRC_HZ    CHIP_HSI_HZ
#define CLK_PLL_IN_HZ (CHIP_HSI_HZ / 2u) /* fixed /2 on F030/F070 */
#else
#error "STM32F0: CFG_CLK_SRC must be CLK_SRC_HSI or CLK_SRC_HSE"
#endif

#define CLK_USE_PLL (CFG_SYSCLK_HZ != CLK_SRC_HZ)
#define CFG_PLL_MUL (CFG_SYSCLK_HZ / CLK_PLL_IN_HZ)

#define SYSCLK_HZ   CFG_SYSCLK_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB1_HZ     (HCLK_HZ / APB1_DIV)
#define APB2_DIV    APB1_DIV
#define APB2_HZ     APB1_HZ
#define APB1_TIM_HZ CLK_TIM_HZ(APB1_HZ, APB1_DIV)
#define APB2_TIM_HZ APB1_TIM_HZ

#define CLK_FLASH_WS (HCLK_HZ > 24000000u ? 1u : 0u)

FW_STATIC_ASSERT(SYSCLK_HZ <= CHIP_SYSCLK_MAX, "STM32F0 runs at 48 MHz at most");
#if CLK_USE_PLL
FW_STATIC_ASSERT(CFG_PLL_MUL >= 2u && CFG_PLL_MUL <= 16u, "PLLMUL out of range x2..x16");
FW_STATIC_ASSERT(CLK_PLL_IN_HZ * CFG_PLL_MUL == CFG_SYSCLK_HZ,
                 "CFG_SYSCLK_HZ must be a multiple of the PLL input (4 MHz from HSI)");
#endif

/* -------------------------------------------------------- clock enables -- */
#define GPIO_CLK_ENABLE(port_idx)                                     \
    do {                                                              \
        RCC->AHBENR |= 1u << (RCC_AHBENR_GPIOAEN_Pos + (port_idx));   \
        (void)RCC->AHBENR;                                            \
    } while (0)

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG          USART1
#define UART_USART1_CLK_ENABLE() (RCC->APB2ENR |= RCC_APB2ENR_USART1EN)
#define UART_USART1_CLK_HZ       APB2_HZ
#define UART_USART1_IRQN         USART1_IRQn
#define UART_USART1_ISR          USART1_IRQHandler
#define UART_USART1_BRR_MUL      1u

#define UART_USART2_REG          USART2
#define UART_USART2_CLK_ENABLE() (RCC->APB1ENR |= RCC_APB1ENR_USART2EN)
#define UART_USART2_CLK_HZ       APB1_HZ
#define UART_USART2_IRQN         USART2_IRQn
#define UART_USART2_ISR          USART2_IRQHandler
#define UART_USART2_BRR_MUL      1u

#endif
