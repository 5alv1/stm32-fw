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
#define FW_SPI_VERSION   3
#define FW_I2C_VERSION   2
#define CHIP_LSI_HZ      32000u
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

/* Every instance above, for the driver's receive interrupt handlers. */
#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2) X(UART_LPUART1)

/* low-power modes (power.h) ---------------------------------------------- */
#define CHIP_PWR_CLK_ENABLE()     ((void)0) /* PWR is always clocked */
#define CHIP_PWR_SET_STOP()       (PWR->LPMCR &= ~PWR_LPMCR_LPMS)
#define CHIP_PWR_SET_STANDBY()    (PWR->LPMCR |= PWR_LPMCR_LPMS)
#define CHIP_PWR_CLEAR_WAKEUP()           \
    do {                                  \
        PWR->WUSCR = PWR_WUSCR_CWUF;      \
        PWR->LPMCR |= PWR_LPMCR_CSSF;     \
    } while (0)
#define CHIP_PWR_WOKE_STANDBY()   ((PWR->PMSR & PWR_PMSR_SBF) != 0u)
#define CHIP_PWR_CLEAR_STANDBY()  (PWR->LPMCR |= PWR_LPMCR_CSSF)
/* Bit n-1 stands for pin WKUPn; there is no WKUP3. */
#define CHIP_WAKEUP_PINS          0xFBu
#define CHIP_PWR_WAKEUP_ENABLE(m) (PWR->WUCR |= (uint32_t)(m))

/* flash (flash.h) ------------------------------------------------------- */
#define FW_FLASH_VERSION 4
#define CHIP_FLASH_WRITE_SIZE 16u /* one ECC word */
#define CHIP_FLASH_PAGE_SIZE 0x2000u

/* EXTI lines ------------------------------------------------------------ */
#define EXTI_LINE_IRQN(line) ((IRQn_Type)(EXTI0_IRQn + (int)(line)))
#define EXTI_VECTORS(X)                                                  \
    X(EXTI0_IRQHandler, 0u, 0u)     X(EXTI1_IRQHandler, 1u, 1u)          \
    X(EXTI2_IRQHandler, 2u, 2u)     X(EXTI3_IRQHandler, 3u, 3u)          \
    X(EXTI4_IRQHandler, 4u, 4u)     X(EXTI5_IRQHandler, 5u, 5u)          \
    X(EXTI6_IRQHandler, 6u, 6u)     X(EXTI7_IRQHandler, 7u, 7u)          \
    X(EXTI8_IRQHandler, 8u, 8u)     X(EXTI9_IRQHandler, 9u, 9u)          \
    X(EXTI10_IRQHandler, 10u, 10u)  X(EXTI11_IRQHandler, 11u, 11u)       \
    X(EXTI12_IRQHandler, 12u, 12u)  X(EXTI13_IRQHandler, 13u, 13u)       \
    X(EXTI14_IRQHandler, 14u, 14u)  X(EXTI15_IRQHandler, 15u, 15u)

/* SPI instances --------------------------------------------------------- */
#define SPI_SPI1_REG          SPI1
#define SPI_SPI1_CLK_ENABLE() (RCC->APB2ENR |= RCC_APB2ENR_SPI1EN)
#define SPI_SPI1_CLK_HZ       APB2_HZ

#define SPI_SPI2_REG          SPI2
#define SPI_SPI2_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_SPI2EN)
#define SPI_SPI2_CLK_HZ       APB1_HZ

/* I2C instances --------------------------------------------------------- */
#define I2C_I2C1_REG          I2C1
#define I2C_I2C1_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_I2C1EN)
#define I2C_I2C1_CLK_HZ       APB1_HZ

#define I2C_I2C2_REG          I2C2
#define I2C_I2C2_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_I2C2EN)
#define I2C_I2C2_CLK_HZ       APB1_HZ

/* timer instances ------------------------------------------------------- */
/* Every timer below, for the driver's interrupt handlers. */
#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM2) X(TIM_TIM3) X(TIM_TIM6)

#define TIM_TIM1_REG          TIM1
#define TIM_TIM1_CLK_ENABLE() (RCC->APB2ENR |= RCC_APB2ENR_TIM1EN)
#define TIM_TIM1_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM1_IRQN         TIM1_UPD_IRQn
#define TIM_TIM1_ISR          TIM1_UPD_IRQHandler

#define TIM_TIM2_REG          TIM2
#define TIM_TIM2_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_TIM2EN)
#define TIM_TIM2_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM2_IRQN         TIM2_IRQn
#define TIM_TIM2_ISR          TIM2_IRQHandler

#define TIM_TIM3_REG          TIM3
#define TIM_TIM3_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_TIM3EN)
#define TIM_TIM3_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM3_IRQN         TIM3_IRQn
#define TIM_TIM3_ISR          TIM3_IRQHandler

#define TIM_TIM6_REG          TIM6
#define TIM_TIM6_CLK_ENABLE() (RCC->APB1LENR |= RCC_APB1LENR_TIM6EN)
#define TIM_TIM6_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM6_IRQN         TIM6_IRQn
#define TIM_TIM6_ISR          TIM6_IRQHandler

/* ADC instances --------------------------------------------------------- */
#define ADC_ADC1_REG          ADC1
#define ADC_ADC1_CLK_ENABLE() (RCC->AHB2ENR |= RCC_AHB2ENR_ADC12EN)
#define ADC_ADC1_CLK_HZ       HCLK_HZ

/* The reset kernel clock is HCLK / 1: 64 MHz, within the 80 MHz limit. Revisit
 * when PLL1 raises HCLK. */
#define ADC_CLOCK_SETUP() ((void)0)
/* A channel must be preselected before it can be converted. */
#define ADC_PRESELECT(adc, ch) ((adc)->PCSEL |= 1u << (ch))

#endif
