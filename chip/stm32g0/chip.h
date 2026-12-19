/* chip/stm32g0/chip.h - STM32G0 family facts and clock-tree derivation.
 *
 * The G0 has a single APB bus and a PLL with M (1..8), N (8..86), R (2..8).
 * Inputs: CFG_CLK_SRC, CFG_SYSCLK_HZ, BOARD_HSE_HZ, BOARD_HSE_BYPASS.
 * Optional overrides: CFG_PLL_M, CFG_PLL_R.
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
#define CHIP_LSI_HZ      32000u
#define CHIP_RESET_HZ    16000000u /* HSI16 */
#define CHIP_HSI_HZ      16000000u
#define CHIP_SYSCLK_MAX  64000000u
#define CHIP_APB_MAX     64000000u
#define CHIP_VCO_MIN     96000000u /* RM0444; ST's HAL header says 64 */
#define CHIP_VCO_MAX     344000000u

/* ----------------------------------------------------------- clock tree -- */
#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_HZ == 0
#error "STM32G0: CFG_CLK_SRC=CLK_SRC_HSE but this board has no HSE (BOARD_HSE_HZ is 0)"
#endif
#define CLK_SRC_HZ BOARD_HSE_HZ
#elif CFG_CLK_SRC == CLK_SRC_HSI
#define CLK_SRC_HZ CHIP_HSI_HZ
#else
#error "STM32G0: CFG_CLK_SRC must be CLK_SRC_HSI or CLK_SRC_HSE"
#endif

#define CLK_USE_PLL (CFG_SYSCLK_HZ != CLK_SRC_HZ)

#ifndef CFG_PLL_M
#define CFG_PLL_M (CLK_SRC_HZ / 4000000u) /* 4 MHz PLL input */
#endif
#define CLK_PLL_REF_HZ (CLK_SRC_HZ / CFG_PLL_M)
#ifndef CFG_PLL_R
#define CFG_PLL_R \
    ((CHIP_VCO_MIN + CFG_SYSCLK_HZ - 1u) / CFG_SYSCLK_HZ < 2u ? 2u : (CHIP_VCO_MIN + CFG_SYSCLK_HZ - 1u) / CFG_SYSCLK_HZ)
#endif
#define CFG_PLL_N  (CFG_SYSCLK_HZ / CLK_PLL_REF_HZ * CFG_PLL_R)
#define CLK_VCO_HZ (CLK_PLL_REF_HZ * CFG_PLL_N)

#define SYSCLK_HZ   CFG_SYSCLK_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB1_HZ     (HCLK_HZ / APB1_DIV)
#define APB2_DIV    APB1_DIV /* single bus: aliases keep generic code working */
#define APB2_HZ     APB1_HZ
#define APB1_TIM_HZ CLK_TIM_HZ(APB1_HZ, APB1_DIV)
#define APB2_TIM_HZ APB1_TIM_HZ

/* Flash wait states, voltage range 1. */
#define CLK_FLASH_WS (HCLK_HZ <= 24000000u ? 0u : HCLK_HZ <= 48000000u ? 1u : 2u)

FW_STATIC_ASSERT(SYSCLK_HZ <= CHIP_SYSCLK_MAX, "STM32G0 runs at 64 MHz at most");
#if CLK_USE_PLL
FW_STATIC_ASSERT(CFG_PLL_M >= 1u && CFG_PLL_M <= 8u, "PLLM out of range 1..8");
FW_STATIC_ASSERT(CLK_PLL_REF_HZ >= 2660000u && CLK_PLL_REF_HZ <= 16000000u, "PLL input out of 2.66-16 MHz");
FW_STATIC_ASSERT(CFG_PLL_N >= 8u && CFG_PLL_N <= 86u, "PLLN out of range 8..86");
FW_STATIC_ASSERT(CFG_PLL_R >= 2u && CFG_PLL_R <= 8u, "PLLR out of range 2..8");
FW_STATIC_ASSERT(CLK_VCO_HZ >= CHIP_VCO_MIN && CLK_VCO_HZ <= CHIP_VCO_MAX, "PLL VCO out of range");
FW_STATIC_ASSERT(CLK_VCO_HZ / CFG_PLL_R == CFG_SYSCLK_HZ, "CFG_SYSCLK_HZ not reachable exactly");
#endif

/* Set a peripheral clock-enable bit and read the register back: ST's errata ask
 * for a delay after enabling a peripheral clock before the peripheral is used.
 * An expression, as some drivers use the enable macros inside one. */
#define CHIP_RCC_ENABLE(reg, bits) ((void)(RCC->reg |= (bits)), (void)RCC->reg)

/* -------------------------------------------------------- clock enables -- */
#define GPIO_CLK_ENABLE(port_idx)         \
    do {                                  \
        RCC->IOPENR |= 1u << (port_idx);  \
        (void)RCC->IOPENR;                \
    } while (0)

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG          USART1
#define UART_USART1_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR2, RCC_APBENR2_USART1EN)
#define UART_USART1_CLK_HZ       APB1_HZ
#define UART_USART1_IRQN         USART1_IRQn
#define UART_USART1_ISR          USART1_IRQHandler
#define UART_USART1_BRR_MUL      1u

#define UART_USART2_REG          USART2
#define UART_USART2_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR1, RCC_APBENR1_USART2EN)
#define UART_USART2_CLK_HZ       APB1_HZ
#define UART_USART2_IRQN         USART2_IRQn
#define UART_USART2_ISR          USART2_IRQHandler
#define UART_USART2_BRR_MUL      1u

/* Every instance above, for the driver's receive interrupt handlers. */
#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2)

/* low-power modes (power.h) ---------------------------------------------- */
#define CHIP_PWR_CLK_ENABLE()          \
    do {                               \
        RCC->APBENR1 |= RCC_APBENR1_PWREN; \
        (void)RCC->APBENR1;              \
    } while (0)
/* The wake-up clock needs no more flash wait states than the PLL's. */
#define CHIP_PWR_BEFORE_STOP()    ((void)0)
/* RCC has no say here: PWR_CR1.LPMS picks the mode (Stop 1, or Standby). */
#define CHIP_PWR_SET_STOP()       (PWR->CR1 = (PWR->CR1 & ~PWR_CR1_LPMS) | 1u)
#define CHIP_PWR_SET_STANDBY()    (PWR->CR1 = (PWR->CR1 & ~PWR_CR1_LPMS) | 3u)
#define CHIP_PWR_CLEAR_WAKEUP()   (PWR->SCR = PWR_SCR_CWUF | PWR_SCR_CSBF)
#define CHIP_PWR_WOKE_STANDBY()   ((PWR->SR1 & PWR_SR1_SBF) != 0u)
#define CHIP_PWR_CLEAR_STANDBY()  (PWR->SCR = PWR_SCR_CSBF)
/* Bit n-1 stands for pin WKUPn. */
#define CHIP_WAKEUP_PINS          0x3Bu
#define CHIP_PWR_WAKEUP_ENABLE(m) (PWR->CR3 |= (uint32_t)(m))
#define CHIP_PWR_WAKEUP_DISABLE(m) (PWR->CR3 &= ~(uint32_t)(m))

/* flash (flash.h) ------------------------------------------------------- */
#define FW_FLASH_VERSION 3
#define CHIP_FLASH_WRITE_SIZE 8u
#define CHIP_FLASH_KEYR  FLASH->KEYR
#define CHIP_FLASH_SR    FLASH->SR
#define CHIP_FLASH_CR    FLASH->CR
#define CHIP_FLASH_LOCK  FLASH_CR_LOCK
#define CHIP_FLASH_PG    FLASH_CR_PG
#define CHIP_FLASH_PER   FLASH_CR_PER
#define CHIP_FLASH_STRT  FLASH_CR_STRT
#define CHIP_FLASH_BUSY  (FLASH_SR_BSY1 | FLASH_SR_CFGBSY)
#define CHIP_FLASH_ERRORS                                                        \
    (FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR |     \
     FLASH_SR_SIZERR | FLASH_SR_PGSERR | FLASH_SR_MISERR | FLASH_SR_FASTERR)
#define CHIP_FLASH_PAGE_FIELDS (FLASH_CR_PNB)
#define CHIP_FLASH_PAGE_SIZE() 2048u
/* The instruction cache can keep lines of what was erased or programmed. Per
 * RM0444 3.3.8 it can be flushed only while disabled: ICEN off, ICRST on and
 * off, ICEN on again. */
#define CHIP_FLASH_CACHE_FLUSH()                       \
    do {                                               \
        if (FLASH->ACR & FLASH_ACR_ICEN) {             \
            FLASH->ACR &= ~FLASH_ACR_ICEN;             \
            FLASH->ACR |= FLASH_ACR_ICRST;             \
            FLASH->ACR &= ~FLASH_ACR_ICRST;            \
            FLASH->ACR |= FLASH_ACR_ICEN;              \
        }                                              \
    } while (0)
/* CR bits that select the page at `off` bytes into the flash. */
#define CHIP_FLASH_PAGE_SEL(off) (((off) / 2048u) << FLASH_CR_PNB_Pos)

/* DMA (dma.h) ----------------------------------------------------------- */
#define FW_DMA_VERSION 1
#define CHIP_DMA(ctrl)         DMA1
#define CHIP_DMA_CHANNEL(ctrl, ch) \
    ((DMA_Channel_TypeDef *)(uintptr_t)(DMA1_Channel1_BASE + 0x14u * ((ch) - 1u)))
#define CHIP_DMA_CMAR(ch)      ((ch)->CMAR)
#define CHIP_DMA_CLK_ENABLE(ctrl)           \
    do {                                    \
        RCC->AHBENR |= RCC_AHBENR_DMA1EN;   \
        (void)RCC->AHBENR;                  \
    } while (0)
/* DMAMUX channel n feeds DMA channel n + 1. */
#define CHIP_DMA_SELECT(ctrl, ch, req) ((DMAMUX1_Channel0 + ((ch) - 1u))->CCR = (req))
#define CHIP_DMA_IRQN(ctrl, ch)                                  \
    ((ch) == 1u   ? DMA1_Channel1_IRQn                           \
     : (ch) <= 3u ? DMA1_Channel2_3_IRQn                         \
                  : DMA1_Ch4_7_DMAMUX1_OVR_IRQn)
#define DMA_VECTORS(X)                                 \
    X(DMA1_Channel1_IRQHandler, 1u, 1u, 1u)            \
    X(DMA1_Channel2_3_IRQHandler, 1u, 2u, 3u)          \
    X(DMA1_Ch4_7_DMAMUX1_OVR_IRQHandler, 1u, 4u, 7u)
/* Routes (request numbers from ST's stm32g0xx_ll_dmamux.h). Seven channels:
 * SPI2 shares 4 and 5 with USART1. */
#ifndef UART_USART1_TX_DMA
#define UART_USART1_TX_DMA     FW_DMA_PICK(UART_USART1_TX, DMA_ROUTE(1, 4, 51))
#endif
#ifndef UART_USART1_RX_DMA
#define UART_USART1_RX_DMA     FW_DMA_PICK(UART_USART1_RX, DMA_ROUTE(1, 5, 50))
#endif
#ifndef UART_USART2_TX_DMA
#define UART_USART2_TX_DMA     FW_DMA_PICK(UART_USART2_TX, DMA_ROUTE(1, 6, 53))
#endif
#ifndef UART_USART2_RX_DMA
#define UART_USART2_RX_DMA     FW_DMA_PICK(UART_USART2_RX, DMA_ROUTE(1, 7, 52))
#endif
#ifndef SPI_SPI1_TX_DMA
#define SPI_SPI1_TX_DMA        FW_DMA_PICK(SPI_SPI1_TX, DMA_ROUTE(1, 3, 17))
#endif
#ifndef SPI_SPI1_RX_DMA
#define SPI_SPI1_RX_DMA        FW_DMA_PICK(SPI_SPI1_RX, DMA_ROUTE(1, 2, 16))
#endif
#ifndef SPI_SPI2_TX_DMA
#define SPI_SPI2_TX_DMA        FW_DMA_PICK(SPI_SPI2_TX, DMA_ROUTE(1, 5, 19))
#endif
#ifndef SPI_SPI2_RX_DMA
#define SPI_SPI2_RX_DMA        FW_DMA_PICK(SPI_SPI2_RX, DMA_ROUTE(1, 4, 18))
#endif
#ifndef ADC_ADC1_DMA
#define ADC_ADC1_DMA           FW_DMA_PICK(ADC_ADC1, DMA_ROUTE(1, 1, 5))
#endif
/* DAC1 requests: LL_DMAMUX_REQ_DAC1_CH1/2 = 8, 9 (stm32g0xx_ll_dmamux.h). */
#ifndef DAC_DAC1_CH1_DMA
#define DAC_DAC1_CH1_DMA       FW_DMA_PICK(DAC_DAC1_CH1, DMA_ROUTE(1, 6, 8))
#endif
#ifndef DAC_DAC1_CH2_DMA
#define DAC_DAC1_CH2_DMA       FW_DMA_PICK(DAC_DAC1_CH2, DMA_ROUTE(1, 7, 9))
#endif
/* I2C routes: request numbers from ST's stm32g0xx_ll_dmamux.h (LL_DMAMUX_REQ_I2Cx_RX/TX =
 * 10, 11, 12, 13). The channels are free to choose with CFG_DMA_USES. */
#ifndef I2C_I2C1_TX_DMA
#define I2C_I2C1_TX_DMA FW_DMA_PICK(I2C_I2C1_TX, DMA_ROUTE(1, 6, 11))
#endif
#ifndef I2C_I2C1_RX_DMA
#define I2C_I2C1_RX_DMA FW_DMA_PICK(I2C_I2C1_RX, DMA_ROUTE(1, 7, 10))
#endif
#ifndef I2C_I2C2_TX_DMA
#define I2C_I2C2_TX_DMA FW_DMA_PICK(I2C_I2C2_TX, DMA_ROUTE(1, 3, 13))
#endif
#ifndef I2C_I2C2_RX_DMA
#define I2C_I2C2_RX_DMA FW_DMA_PICK(I2C_I2C2_RX, DMA_ROUTE(1, 2, 12))
#endif
/* For CFG_DMA_USES (dma.h): every route above, and where a channel is free to choose. */
#define CHIP_DMA_NAMES(X) \
    X(UART_USART1_TX) X(UART_USART1_RX) X(UART_USART2_TX) \
    X(UART_USART2_RX) X(SPI_SPI1_TX) X(SPI_SPI1_RX) \
    X(SPI_SPI2_TX) X(SPI_SPI2_RX) X(ADC_ADC1) \
    X(DAC_DAC1_CH1) X(DAC_DAC1_CH2) X(I2C_I2C1_TX) X(I2C_I2C1_RX) X(I2C_I2C2_TX) X(I2C_I2C2_RX)
#define CHIP_DMA_COUNT        7u
#define CHIP_DMA_AUTO_CTRL(k) (1u)
#define CHIP_DMA_AUTO_CH(k)   ((k) + 1u)

/* EXTI lines ------------------------------------------------------------ */
#define EXTI_LINE_IRQN(line) \
    ((line) < 2u ? EXTI0_1_IRQn : (line) < 4u ? EXTI2_3_IRQn : EXTI4_15_IRQn)
#define EXTI_VECTORS(X)              \
    X(EXTI0_1_IRQHandler, 0u, 1u)    \
    X(EXTI2_3_IRQHandler, 2u, 3u)    \
    X(EXTI4_15_IRQHandler, 4u, 15u)

/* SPI instances --------------------------------------------------------- */
#define SPI_SPI1_REG          SPI1
#define SPI_SPI1_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR2, RCC_APBENR2_SPI1EN)
#define SPI_SPI1_CLK_HZ       APB1_HZ
#define SPI_SPI1_IRQN       SPI1_IRQn
#define SPI_SPI1_ISR        SPI1_IRQHandler

#define SPI_SPI2_REG          SPI2
#define SPI_SPI2_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR1, RCC_APBENR1_SPI2EN)
#define SPI_SPI2_CLK_HZ       APB1_HZ
#define SPI_SPI2_IRQN       SPI2_IRQn
#define SPI_SPI2_ISR        SPI2_IRQHandler

/* Every instance above, for spi_irq.c's interrupt handlers. */
#define SPI_VECTORS(X) X(SPI_SPI1) X(SPI_SPI2)

/* I2S1 is SPI1's I2S mode. Its kernel clock is RCC_CCIPR.I2S1SEL: SYSCLK
 * after reset, and the enable below makes sure of it. DMA routes are SPI1's:
 * the I2S shares the requests. */
#define FW_I2S_VERSION 1
#define CHIP_HAS_I2S   1
#define I2S_I2S1_REG          SPI1
#define I2S_I2S1_CLK_ENABLE() (CHIP_RCC_ENABLE(APBENR2, RCC_APBENR2_SPI1EN), \
                               (void)(RCC->CCIPR &= ~RCC_CCIPR_I2S1SEL))
#define I2S_I2S1_CLK_HZ       SYSCLK_HZ
#define I2S_I2S1_TX_DMA       SPI_SPI1_TX_DMA
#define I2S_I2S1_RX_DMA       SPI_SPI1_RX_DMA

/* I2C instances --------------------------------------------------------- */
#define I2C_I2C1_REG          I2C1
#define I2C_I2C1_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR1, RCC_APBENR1_I2C1EN)
#define I2C_I2C1_CLK_HZ       APB1_HZ
#define I2C_I2C1_IRQN         I2C1_IRQn
#define I2C_I2C1_ISR          I2C1_IRQHandler
#define I2C_I2C1_ER_IRQN      I2C1_IRQn /* one line for both */

#define I2C_I2C2_REG          I2C2
#define I2C_I2C2_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR1, RCC_APBENR1_I2C2EN)
#define I2C_I2C2_CLK_HZ       APB1_HZ
#define I2C_I2C2_IRQN         I2C2_IRQn
#define I2C_I2C2_ISR          I2C2_IRQHandler
#define I2C_I2C2_ER_IRQN      I2C2_IRQn

#define I2C_VECTORS(X) X(I2C_I2C1) X(I2C_I2C2)

/* timer instances ------------------------------------------------------- */
/* Every timer below, for the driver's interrupt handlers. */
#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM2) X(TIM_TIM3) X(TIM_TIM14)

#define TIM_TIM1_REG          TIM1
#define TIM_TIM1_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR2, RCC_APBENR2_TIM1EN)
#define TIM_TIM1_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM1_IRQN         TIM1_BRK_UP_TRG_COM_IRQn
#define TIM_TIM1_ISR          TIM1_BRK_UP_TRG_COM_IRQHandler

#define TIM_TIM2_REG          TIM2
#define TIM_TIM2_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR1, RCC_APBENR1_TIM2EN)
#define TIM_TIM2_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM2_IRQN         TIM2_IRQn
#define TIM_TIM2_ISR          TIM2_IRQHandler

#define TIM_TIM3_REG          TIM3
#define TIM_TIM3_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR1, RCC_APBENR1_TIM3EN)
#define TIM_TIM3_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM3_IRQN         TIM3_IRQn
#define TIM_TIM3_ISR          TIM3_IRQHandler

#define TIM_TIM14_REG          TIM14
#define TIM_TIM14_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR2, RCC_APBENR2_TIM14EN)
#define TIM_TIM14_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM14_IRQN         TIM14_IRQn
#define TIM_TIM14_ISR          TIM14_IRQHandler

/* ADC instances --------------------------------------------------------- */
#define ADC_ADC1_REG          ADC1
#define ADC_ADC1_CLK_ENABLE() CHIP_RCC_ENABLE(APBENR2, RCC_APBENR2_ADCEN)
#define ADC_ADC1_CLK_HZ       APB2_HZ

/* ------------------------------------------------------------------- CRC -- */
#define FW_CRC_VERSION 2
#define CRC_CLK_ENABLE()            \
    do {                            \
        RCC->AHBENR |= RCC_AHBENR_CRCEN; \
        (void)RCC->AHBENR;        \
    } while (0)

/* ------------------------------------------------------------------- DAC -- */
#if defined(DAC1)
#define FW_DAC_VERSION 1
#define DAC_DAC1_REG      DAC1
#define DAC_DAC1_CHANNELS 2u
#define DAC_DAC1_CLK_ENABLE()                    \
    do {                                         \
        RCC->APBENR1 |= RCC_APBENR1_DAC1EN;      \
        (void)RCC->APBENR1;                      \
    } while (0)
/* CR.TSEL codes of the timers' TRGO (LL_DAC_TRIG_EXT_*_TRGO, stm32g0xx_ll_dac.h). */
#define DAC_TRIG_TIM_TIM1 1u
#define DAC_TRIG_TIM_TIM2 2u
#define DAC_TRIG_TIM_TIM3 3u
#endif

/* ------------------------------------------------------------------- RTC --
 * Its EXTI line (19) is direct and unmasked from reset. */
#define FW_RTC_VERSION 2
#define CHIP_RTC_IRQN     RTC_TAMP_IRQn
#define CHIP_RTC_ISR      RTC_TAMP_IRQHandler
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
        RCC->APBENR1 |= RCC_APBENR1_PWREN | RCC_APBENR1_RTCAPBEN; \
        (void)RCC->APBENR1;                \
        PWR->CR1 |= PWR_CR1_DBP;           \
        while (!(PWR->CR1 & PWR_CR1_DBP)) { \
        }                                  \
    } while (0)
#define CHIP_RTC_EXTI_ENABLE() ((void)0)
#define CHIP_RTC_EXTI_CLEAR()  ((void)0)

#endif
