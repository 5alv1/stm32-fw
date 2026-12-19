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
#define FW_SPI_VERSION   2
#define FW_I2C_VERSION   2
#define CHIP_LSI_HZ      40000u
#define CHIP_RESET_HZ    8000000u /* HSI */
#define CHIP_HSI_HZ      8000000u
#define CHIP_SYSCLK_MAX  48000000u
#define CHIP_APB_MAX     48000000u

/* ----------------------------------------------------------- clock tree -- */
#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_HZ == 0
#error "STM32F0: CFG_CLK_SRC=CLK_SRC_HSE but this board has no HSE (BOARD_HSE_HZ is 0)"
#endif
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
#if CFG_CLK_SRC == CLK_SRC_HSE
FW_STATIC_ASSERT(CFG_PLL_PREDIV >= 1u && CFG_PLL_PREDIV <= 16u,
                 "CFG_PLL_PREDIV must be 1..16 (RCC_CFGR2.PREDIV)");
#endif
FW_STATIC_ASSERT(CLK_PLL_IN_HZ >= 1000000u && CLK_PLL_IN_HZ <= 24000000u, "PLL input out of 1-24 MHz");
FW_STATIC_ASSERT(CFG_PLL_MUL >= 2u && CFG_PLL_MUL <= 16u, "PLLMUL out of range x2..x16");
FW_STATIC_ASSERT(CFG_SYSCLK_HZ >= 16000000u, "PLL output below 16 MHz");
FW_STATIC_ASSERT(CLK_PLL_IN_HZ * CFG_PLL_MUL == CFG_SYSCLK_HZ,
                 "CFG_SYSCLK_HZ must be a multiple of the PLL input (4 MHz from HSI)");
#endif

/* Set a peripheral clock-enable bit and read the register back: ST's errata ask
 * for a delay after enabling a peripheral clock before the peripheral is used.
 * An expression, as some drivers use the enable macros inside one. */
#define CHIP_RCC_ENABLE(reg, bits) ((void)(RCC->reg |= (bits)), (void)RCC->reg)

/* -------------------------------------------------------- clock enables -- */
#define GPIO_CLK_ENABLE(port_idx)                                     \
    do {                                                              \
        RCC->AHBENR |= 1u << (RCC_AHBENR_GPIOAEN_Pos + (port_idx));   \
        (void)RCC->AHBENR;                                            \
    } while (0)

/* GPIO_OSPEEDR: on the F0 the encoding is 00 low, 01 medium, 11 high, and 10 is
 * low again (RM0360; ST's HAL GPIO_SPEED_FREQ_HIGH is 3). enum gpio_speed
 * (LOW, MED, HIGH, VHIGH = 0..3) maps HIGH and VHIGH to 3. */
#define CHIP_GPIO_SPEED(s) ((s) >= 2u ? 3u : (uint32_t)(s))

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG          USART1
#define UART_USART1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_USART1EN)
#define UART_USART1_CLK_HZ       APB2_HZ
#define UART_USART1_IRQN         USART1_IRQn
#define UART_USART1_ISR          USART1_IRQHandler
#define UART_USART1_BRR_MUL      1u

#define UART_USART2_REG          USART2
#define UART_USART2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_USART2EN)
#define UART_USART2_CLK_HZ       APB1_HZ
#define UART_USART2_IRQN         USART2_IRQn
#define UART_USART2_ISR          USART2_IRQHandler
#define UART_USART2_BRR_MUL      1u

/* Every instance above, for the driver's receive interrupt handlers. */
#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2)

/* low-power modes (power.h) ---------------------------------------------- */
#define CHIP_PWR_CLK_ENABLE()                  \
    do {                                       \
        RCC->APB1ENR |= RCC_APB1ENR_PWREN;     \
        (void)RCC->APB1ENR;                    \
    } while (0)
/* The wake-up clock needs no more flash wait states than the PLL's. */
#define CHIP_PWR_BEFORE_STOP()    ((void)0)
/* Flash can't be trusted right after the wake-up (power.c). */
#define CHIP_PWR_STOP_FROM_RAM    1
/* Stop with the regulator in low-power mode; PDDS picks Standby instead. */
#define CHIP_PWR_SET_STOP()       (PWR->CR = (PWR->CR & ~PWR_CR_PDDS) | PWR_CR_LPDS)
#define CHIP_PWR_SET_STANDBY()    (PWR->CR |= PWR_CR_PDDS)
#define CHIP_PWR_CLEAR_WAKEUP()   (PWR->CR |= PWR_CR_CWUF | PWR_CR_CSBF)
#define CHIP_PWR_WOKE_STANDBY()   ((PWR->CSR & PWR_CSR_SBF) != 0u)
#define CHIP_PWR_CLEAR_STANDBY()  (PWR->CR |= PWR_CR_CSBF)
/* Bit n-1 stands for pin WKUPn. */
#define CHIP_WAKEUP_PINS          0x03u
#define CHIP_PWR_WAKEUP_ENABLE(m) (PWR->CSR |= (uint32_t)(m) << PWR_CSR_EWUP1_Pos)
#define CHIP_PWR_WAKEUP_DISABLE(m) (PWR->CSR &= ~((uint32_t)(m) << PWR_CSR_EWUP1_Pos))
/* Standby entry order. ST's errata (ES0219 2.1.1, ES0182 2.2.6, ES0287 2.2.4)
 * for these chips: disable the wake-up sources, clear the flags, enable them
 * again: a source held high while the flag is cleared masks later edges. */
#define CHIP_PWR_CLEAR_BEFORE_ENABLE 1

/* flash (flash.h) ------------------------------------------------------- */
#define FW_FLASH_VERSION 1
#define CHIP_FLASH_WRITE_SIZE 2u
/* 2 KB pages on the big parts, 1 KB on the others. */
#if defined(STM32F030xC) || defined(STM32F070xB) || defined(STM32F071xB) || \
    defined(STM32F072xB) || defined(STM32F078xx) || defined(STM32F091xC) || defined(STM32F098xx)
#define CHIP_FLASH_PAGE_SIZE 2048u
#else
#define CHIP_FLASH_PAGE_SIZE 1024u
#endif

/* DMA (dma.h) ----------------------------------------------------------- */
#define FW_DMA_VERSION 1
#define CHIP_DMA(ctrl)         DMA1
#define CHIP_DMA_CHANNEL(ctrl, ch) \
    ((DMA_Channel_TypeDef *)(uintptr_t)(DMA1_Channel1_BASE + 0x14u * ((ch) - 1u)))
#define CHIP_DMA_CMAR(ch)      ((ch)->CMAR)
#define CHIP_DMA_CLK_ENABLE(ctrl)          \
    do {                                   \
        RCC->AHBENR |= RCC_AHBENR_DMAEN;   \
        (void)RCC->AHBENR;                 \
    } while (0)
#define CHIP_DMA_SELECT(ctrl, ch, req) ((void)0) /* fixed wiring */
#define CHIP_DMA_IRQN(ctrl, ch) \
    ((ch) == 1u ? DMA1_Channel1_IRQn : (ch) <= 3u ? DMA1_Channel2_3_IRQn : DMA1_Channel4_5_IRQn)
#define DMA_VECTORS(X)                    \
    X(DMA1_Channel1_IRQHandler, 1u, 1u, 1u)   \
    X(DMA1_Channel2_3_IRQHandler, 1u, 2u, 3u) \
    X(DMA1_Channel4_5_IRQHandler, 1u, 4u, 5u)
/* Routes: fixed by the hardware, so SPI2 and USART2 cannot run together. */
#ifndef UART_USART1_TX_DMA
#define UART_USART1_TX_DMA     FW_DMA_PICK(UART_USART1_TX, DMA_ROUTE(1, 2, 0))
#endif
#ifndef UART_USART1_RX_DMA
#define UART_USART1_RX_DMA     FW_DMA_PICK(UART_USART1_RX, DMA_ROUTE(1, 3, 0))
#endif
#ifndef UART_USART2_TX_DMA
#define UART_USART2_TX_DMA     FW_DMA_PICK(UART_USART2_TX, DMA_ROUTE(1, 4, 0))
#endif
#ifndef UART_USART2_RX_DMA
#define UART_USART2_RX_DMA     FW_DMA_PICK(UART_USART2_RX, DMA_ROUTE(1, 5, 0))
#endif
#ifndef SPI_SPI1_TX_DMA
#define SPI_SPI1_TX_DMA        FW_DMA_PICK(SPI_SPI1_TX, DMA_ROUTE(1, 3, 0))
#endif
#ifndef SPI_SPI1_RX_DMA
#define SPI_SPI1_RX_DMA        FW_DMA_PICK(SPI_SPI1_RX, DMA_ROUTE(1, 2, 0))
#endif
#ifndef SPI_SPI2_TX_DMA
#define SPI_SPI2_TX_DMA        FW_DMA_PICK(SPI_SPI2_TX, DMA_ROUTE(1, 5, 0))
#endif
#ifndef SPI_SPI2_RX_DMA
#define SPI_SPI2_RX_DMA        FW_DMA_PICK(SPI_SPI2_RX, DMA_ROUTE(1, 4, 0))
#endif
#ifndef ADC_ADC1_DMA
#define ADC_ADC1_DMA           FW_DMA_PICK(ADC_ADC1, DMA_ROUTE(1, 1, 0))
#endif
/* I2C1 routes: channels from ST's STM32CubeF0 example
 * Projects/STM32F030R8-Nucleo/Examples/I2C/I2C_TwoBoards_ComDMA (main.h: TX DMA1_Channel2,
 * RX DMA1_Channel3). No source for I2C2 at hand, so it has no route: define
 * I2C_I2C2_TX_DMA / _RX_DMA yourself (RM0360 DMA request table). */
#ifndef I2C_I2C1_TX_DMA
#define I2C_I2C1_TX_DMA FW_DMA_PICK(I2C_I2C1_TX, DMA_ROUTE(1, 2, 0))
#endif
#ifndef I2C_I2C1_RX_DMA
#define I2C_I2C1_RX_DMA FW_DMA_PICK(I2C_I2C1_RX, DMA_ROUTE(1, 3, 0))
#endif
/* For CFG_DMA_USES (dma.h): every route above. */
#define CHIP_DMA_NAMES(X) \
    X(UART_USART1_TX) X(UART_USART1_RX) X(UART_USART2_TX) \
    X(UART_USART2_RX) X(SPI_SPI1_TX) X(SPI_SPI1_RX) \
    X(SPI_SPI2_TX) X(SPI_SPI2_RX) X(ADC_ADC1) \
    X(I2C_I2C1_TX) X(I2C_I2C1_RX)

/* EXTI lines ------------------------------------------------------------ */
#define SYSCFG_CLK_ENABLE()                               \
    do {                                                  \
        RCC->APB2ENR |= RCC_APB2ENR_SYSCFGCOMPEN;         \
        (void)RCC->APB2ENR;                               \
    } while (0)
#define EXTI_LINE_IRQN(line) \
    ((line) < 2u ? EXTI0_1_IRQn : (line) < 4u ? EXTI2_3_IRQn : EXTI4_15_IRQn)
#define EXTI_VECTORS(X)              \
    X(EXTI0_1_IRQHandler, 0u, 1u)    \
    X(EXTI2_3_IRQHandler, 2u, 3u)    \
    X(EXTI4_15_IRQHandler, 4u, 15u)

/* SPI instances --------------------------------------------------------- */
#define SPI_SPI1_REG          SPI1
#define SPI_SPI1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_SPI1EN)
#define SPI_SPI1_CLK_HZ       APB2_HZ
#define SPI_SPI1_IRQN       SPI1_IRQn
#define SPI_SPI1_ISR        SPI1_IRQHandler

#define SPI_SPI2_REG          SPI2
#define SPI_SPI2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_SPI2EN)
#define SPI_SPI2_CLK_HZ       APB1_HZ
#define SPI_SPI2_IRQN       SPI2_IRQn
#define SPI_SPI2_ISR        SPI2_IRQHandler

/* Every instance above, for spi_irq.c's interrupt handlers. */
#define SPI_VECTORS(X) X(SPI_SPI1) X(SPI_SPI2)

/* I2C instances --------------------------------------------------------- */
#define I2C_I2C1_REG          I2C1
#define I2C_I2C1_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_I2C1EN)
#define I2C_I2C1_CLK_HZ       CHIP_HSI_HZ /* RCC_CFGR3.I2C1SW = 0 */
#define I2C_I2C1_IRQN         I2C1_IRQn
#define I2C_I2C1_ISR          I2C1_IRQHandler
#define I2C_I2C1_ER_IRQN      I2C1_IRQn /* one line for both */

#define I2C_I2C2_REG          I2C2
#define I2C_I2C2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_I2C2EN)
#define I2C_I2C2_CLK_HZ       APB1_HZ
#define I2C_I2C2_IRQN         I2C2_IRQn
#define I2C_I2C2_ISR          I2C2_IRQHandler
#define I2C_I2C2_ER_IRQN      I2C2_IRQn

#define I2C_VECTORS(X) X(I2C_I2C1) X(I2C_I2C2)
/* ES0219 2.8.7: reads over 255 bytes in the background step with 1-byte reloads. */
#define CHIP_I2C_RX_RELOAD_BYTE 1

/* timer instances ------------------------------------------------------- */
/* Every timer below, for the driver's interrupt handlers. */
#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM3) X(TIM_TIM14) X(TIM_TIM16)

#define TIM_TIM1_REG          TIM1
#define TIM_TIM1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_TIM1EN)
#define TIM_TIM1_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM1_IRQN         TIM1_BRK_UP_TRG_COM_IRQn
#define TIM_TIM1_ISR          TIM1_BRK_UP_TRG_COM_IRQHandler

#define TIM_TIM3_REG          TIM3
#define TIM_TIM3_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_TIM3EN)
#define TIM_TIM3_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM3_IRQN         TIM3_IRQn
#define TIM_TIM3_ISR          TIM3_IRQHandler

#define TIM_TIM14_REG          TIM14
#define TIM_TIM14_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_TIM14EN)
#define TIM_TIM14_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM14_IRQN         TIM14_IRQn
#define TIM_TIM14_ISR          TIM14_IRQHandler

#define TIM_TIM16_REG          TIM16
#define TIM_TIM16_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_TIM16EN)
#define TIM_TIM16_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM16_IRQN         TIM16_IRQn
#define TIM_TIM16_ISR          TIM16_IRQHandler

/* ADC instances --------------------------------------------------------- */
#define ADC_ADC1_REG          ADC1
#define ADC_ADC1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_ADCEN)
#define ADC_ADC1_CLK_HZ       APB2_HZ

/* ------------------------------------------------------------------- CRC -- */
#define FW_CRC_VERSION 2
#define CRC_CLK_ENABLE()            \
    do {                            \
        RCC->AHBENR |= RCC_AHBENR_CRCEN; \
        (void)RCC->AHBENR;        \
    } while (0)

/* ------------------------------------------------------------------- RTC --
 * No wake-up timer on the F030: alarm A, on EXTI line 17. */
#define FW_RTC_VERSION 1
#define CHIP_RTC_IRQN     RTC_IRQn
#define CHIP_RTC_ISR      RTC_IRQHandler
#define CHIP_RTC_BDCR     RCC->BDCR
#define CHIP_RTC_LSEON    RCC_BDCR_LSEON
#define CHIP_RTC_LSERDY   RCC_BDCR_LSERDY
#define CHIP_RTC_SEL_POS  RCC_BDCR_RTCSEL_Pos
#define CHIP_RTC_SEL_MASK RCC_BDCR_RTCSEL
#define CHIP_RTC_RTCEN    RCC_BDCR_RTCEN
#define CHIP_RTC_BDRST    RCC_BDCR_BDRST
#define CHIP_RTC_KEEP     (RCC_BDCR_LSEON | RCC_BDCR_LSEBYP) /* survives that reset */
#define CHIP_RTC_LSI_REG  RCC->CSR
#define CHIP_RTC_LSION    RCC_CSR_LSION
#define CHIP_RTC_LSIRDY   RCC_CSR_LSIRDY
/* Lets the backup domain (where the RTC lives) be written. */
#define CHIP_RTC_UNLOCK_BACKUP() \
    do {                               \
        RCC->APB1ENR |= RCC_APB1ENR_PWREN; \
        (void)RCC->APB1ENR;                \
        PWR->CR |= PWR_CR_DBP;             \
        while (!(PWR->CR & PWR_CR_DBP)) {  \
        }                                  \
    } while (0)
#define CHIP_RTC_EXTI_ENABLE() (EXTI->RTSR |= 1u << 17, EXTI->IMR |= 1u << 17)
#define CHIP_RTC_EXTI_CLEAR()  (EXTI->PR = 1u << 17)

#endif
