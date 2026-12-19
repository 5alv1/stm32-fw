/* chip/stm32f4/chip.h - STM32F4 family facts and clock-tree derivation.
 *
 * Inputs (config.h / board.h):
 *   CFG_CLK_SRC     CLK_SRC_HSI or CLK_SRC_HSE
 *   CFG_SYSCLK_HZ   target core clock
 *   BOARD_HSE_HZ, BOARD_HSE_BYPASS
 *   CHIP_SYSCLK_MAX, CHIP_APB1_MAX, CHIP_APB2_MAX, CHIP_VCO_MIN (board.mk -D)
 * Optional overrides: CFG_PLL_M, CFG_PLL_P (N and Q are then derived).
 */
#ifndef FW_CHIP_H
#define FW_CHIP_H

/* Normally reached through fw.h; including it here as well lets an editor
 * open this header on its own with config.h and board.h in scope. */
#include "fw_base.h"
#include "clock_util.h"

#define FW_USART_VERSION 1
#define FW_SPI_VERSION   1
#define FW_I2C_VERSION   1
#define CHIP_LSI_HZ      32000u
#define CHIP_RESET_HZ    16000000u /* HSI */
#define CHIP_HSI_HZ      16000000u

#ifndef CHIP_VCO_MIN
#define CHIP_VCO_MIN 100000000u /* F401 is 192 MHz: set in board.mk */
#endif
#define CHIP_VCO_MAX 432000000u

/* ----------------------------------------------------------- clock tree -- */
#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_HZ == 0
#error "STM32F4: CFG_CLK_SRC=CLK_SRC_HSE but this board has no HSE (BOARD_HSE_HZ is 0)"
#endif
#define CLK_SRC_HZ BOARD_HSE_HZ
#elif CFG_CLK_SRC == CLK_SRC_HSI
#define CLK_SRC_HZ CHIP_HSI_HZ
#else
#error "STM32F4: CFG_CLK_SRC must be CLK_SRC_HSI or CLK_SRC_HSE"
#endif

#define CLK_USE_PLL (CFG_SYSCLK_HZ != CLK_SRC_HZ)

#ifndef CFG_PLL_M
#define CFG_PLL_M (CLK_SRC_HZ / 2000000u) /* 2 MHz PLL input: lowest jitter */
#endif
#define CLK_PLL_REF_HZ (CLK_SRC_HZ / CFG_PLL_M)
#ifndef CFG_PLL_P
#define CFG_PLL_P CLK_EVEN_DIV_FOR_VCO(CFG_SYSCLK_HZ, CHIP_VCO_MIN)
#endif
#define CFG_PLL_N  (CFG_SYSCLK_HZ / CLK_PLL_REF_HZ * CFG_PLL_P)
#define CLK_VCO_HZ (CLK_PLL_REF_HZ * CFG_PLL_N)
#define CFG_PLL_Q  ((CLK_VCO_HZ + 47999999u) / 48000000u) /* USB/SDIO <= 48 MHz */

#define SYSCLK_HZ   CFG_SYSCLK_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB1_MAX)
#define APB2_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB2_MAX)
#define APB1_HZ     (HCLK_HZ / APB1_DIV)
#define APB2_HZ     (HCLK_HZ / APB2_DIV)
#define APB1_TIM_HZ CLK_TIM_HZ(APB1_HZ, APB1_DIV)
#define APB2_TIM_HZ CLK_TIM_HZ(APB2_HZ, APB2_DIV)

/* Flash wait states at 2.7-3.6 V: one per 30 MHz. */
#define CLK_FLASH_WS ((HCLK_HZ - 1u) / 30000000u)

FW_STATIC_ASSERT(SYSCLK_HZ <= CHIP_SYSCLK_MAX, "CFG_SYSCLK_HZ above this chip's maximum");
#if CLK_USE_PLL
FW_STATIC_ASSERT(CLK_PLL_REF_HZ >= 1000000u && CLK_PLL_REF_HZ <= 2000000u,
                 "PLL input must be 1-2 MHz: adjust CFG_PLL_M");
FW_STATIC_ASSERT(CFG_PLL_M >= 2u && CFG_PLL_M <= 63u, "PLLM out of range 2..63");
FW_STATIC_ASSERT(CFG_PLL_N >= 50u && CFG_PLL_N <= 432u, "PLLN out of range 50..432");
FW_STATIC_ASSERT(CLK_VCO_HZ >= CHIP_VCO_MIN && CLK_VCO_HZ <= CHIP_VCO_MAX, "PLL VCO out of range");
FW_STATIC_ASSERT(CFG_PLL_P == 2u || CFG_PLL_P == 4u || CFG_PLL_P == 6u || CFG_PLL_P == 8u,
                 "CFG_PLL_P must be 2, 4, 6 or 8 (RCC_PLLCFGR.PLLP)");
FW_STATIC_ASSERT(CLK_VCO_HZ / CFG_PLL_P == CFG_SYSCLK_HZ,
                 "CFG_SYSCLK_HZ is not reachable exactly with this PLL input");
FW_STATIC_ASSERT(CFG_PLL_Q >= 2u && CFG_PLL_Q <= 15u, "PLLQ out of range 2..15");
#endif

/* Set a peripheral clock-enable bit and read the register back: ST's errata ask
 * for a delay after enabling a peripheral clock before the peripheral is used.
 * An expression, as some drivers use the enable macros inside one. */
#define CHIP_RCC_ENABLE(reg, bits) ((void)(RCC->reg |= (bits)), (void)RCC->reg)

/* -------------------------------------------------------- clock enables -- */
#define GPIO_CLK_ENABLE(port_idx)                   \
    do {                                            \
        RCC->AHB1ENR |= 1u << (port_idx);           \
        (void)RCC->AHB1ENR; /* wait for the bus */  \
    } while (0)

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG         USART1
#define UART_USART1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_USART1EN)
#define UART_USART1_CLK_HZ      APB2_HZ
#define UART_USART1_IRQN        USART1_IRQn
#define UART_USART1_ISR         USART1_IRQHandler
#define UART_USART1_BRR_MUL     1u

#define UART_USART2_REG         USART2
#define UART_USART2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_USART2EN)
#define UART_USART2_CLK_HZ      APB1_HZ
#define UART_USART2_IRQN        USART2_IRQn
#define UART_USART2_ISR         USART2_IRQHandler
#define UART_USART2_BRR_MUL     1u

#define UART_USART6_REG         USART6
#define UART_USART6_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_USART6EN)
#define UART_USART6_CLK_HZ      APB2_HZ
#define UART_USART6_IRQN        USART6_IRQn
#define UART_USART6_ISR         USART6_IRQHandler
#define UART_USART6_BRR_MUL     1u

/* Every instance above, for the driver's receive interrupt handlers. */
#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2) X(UART_USART6)

/* low-power modes (power.h) ---------------------------------------------- */
#define CHIP_PWR_CLK_ENABLE()                  \
    do {                                       \
        RCC->APB1ENR |= RCC_APB1ENR_PWREN;     \
        (void)RCC->APB1ENR;                    \
    } while (0)
/* The wake-up clock needs no more flash wait states than the PLL's. */
#define CHIP_PWR_BEFORE_STOP()    ((void)0)
/* Stop with the regulator in low-power mode; PDDS picks Standby instead. */
#define CHIP_PWR_SET_STOP()       (PWR->CR = (PWR->CR & ~PWR_CR_PDDS) | PWR_CR_LPDS)
#define CHIP_PWR_SET_STANDBY()    (PWR->CR |= PWR_CR_PDDS)
#define CHIP_PWR_CLEAR_WAKEUP()   (PWR->CR |= PWR_CR_CWUF | PWR_CR_CSBF)
#define CHIP_PWR_WOKE_STANDBY()   ((PWR->CSR & PWR_CSR_SBF) != 0u)
#define CHIP_PWR_CLEAR_STANDBY()  (PWR->CR |= PWR_CR_CSBF)
/* Bit n-1 stands for pin WKUPn. */
#define CHIP_WAKEUP_PINS          0x01u
#define CHIP_PWR_WAKEUP_ENABLE(m) (PWR->CSR |= (m) ? PWR_CSR_EWUP : 0u)
#define CHIP_PWR_WAKEUP_DISABLE(m) (PWR->CSR &= (m) ? ~PWR_CSR_EWUP : ~0u)
/* Standby entry order. ST's errata (ES0219 2.1.1, ES0182 2.2.6, ES0287 2.2.4)
 * for these chips: disable the wake-up sources, clear the flags, enable them
 * again: a source held high while the flag is cleared masks later edges. */
#define CHIP_PWR_CLEAR_BEFORE_ENABLE 1

/* flash (flash.h) ------------------------------------------------------- */
#define FW_FLASH_VERSION 2
#define CHIP_FLASH_WRITE_SIZE 4u /* x32 parallelism: needs VDD >= 2.7 V */

/* DMA (dma.h) ----------------------------------------------------------- */
#define FW_DMA_VERSION 2
#define CHIP_DMA(ctrl) ((ctrl) == 1u ? DMA1 : DMA2)
#define CHIP_DMA_STREAM(ctrl, s)                                           \
    ((DMA_Stream_TypeDef *)(uintptr_t)(((ctrl) == 1u ? DMA1_Stream0_BASE   \
                                                     : DMA2_Stream0_BASE) + 0x18u * (s)))
#define CHIP_DMA_CLK_ENABLE(ctrl)                                                  \
    do {                                                                           \
        RCC->AHB1ENR |= (ctrl) == 1u ? RCC_AHB1ENR_DMA1EN : RCC_AHB1ENR_DMA2EN;    \
        (void)RCC->AHB1ENR;                                                        \
    } while (0)
#define CHIP_DMA_IRQN(ctrl, s)                                                     \
    ((ctrl) == 1u                                                                  \
         ? ((s) < 7u ? (IRQn_Type)((int)DMA1_Stream0_IRQn + (int)(s)) : DMA1_Stream7_IRQn) \
         : ((s) < 5u ? (IRQn_Type)((int)DMA2_Stream0_IRQn + (int)(s))              \
                     : (IRQn_Type)((int)DMA2_Stream5_IRQn + (int)(s) - 5)))
#define DMA_VECTORS(X)                                                                  \
    X(DMA1_Stream0_IRQHandler, 1u, 0u, 0u) X(DMA1_Stream1_IRQHandler, 1u, 1u, 1u)       \
    X(DMA1_Stream2_IRQHandler, 1u, 2u, 2u) X(DMA1_Stream3_IRQHandler, 1u, 3u, 3u)       \
    X(DMA1_Stream4_IRQHandler, 1u, 4u, 4u) X(DMA1_Stream5_IRQHandler, 1u, 5u, 5u)       \
    X(DMA1_Stream6_IRQHandler, 1u, 6u, 6u) X(DMA1_Stream7_IRQHandler, 1u, 7u, 7u)       \
    X(DMA2_Stream0_IRQHandler, 2u, 0u, 0u) X(DMA2_Stream1_IRQHandler, 2u, 1u, 1u)       \
    X(DMA2_Stream2_IRQHandler, 2u, 2u, 2u) X(DMA2_Stream3_IRQHandler, 2u, 3u, 3u)       \
    X(DMA2_Stream4_IRQHandler, 2u, 4u, 4u) X(DMA2_Stream5_IRQHandler, 2u, 5u, 5u)       \
    X(DMA2_Stream6_IRQHandler, 2u, 6u, 6u) X(DMA2_Stream7_IRQHandler, 2u, 7u, 7u)
/* Routes (controller, stream, channel). USART1 and USART6 share the TX stream. */
#ifndef UART_USART1_TX_DMA
#define UART_USART1_TX_DMA     FW_DMA_PICK(UART_USART1_TX, DMA_ROUTE(2, 7, 4))
#endif
#ifndef UART_USART1_RX_DMA
#define UART_USART1_RX_DMA     FW_DMA_PICK(UART_USART1_RX, DMA_ROUTE(2, 5, 4))
#endif
#ifndef UART_USART2_TX_DMA
#define UART_USART2_TX_DMA     FW_DMA_PICK(UART_USART2_TX, DMA_ROUTE(1, 6, 4))
#endif
#ifndef UART_USART2_RX_DMA
#define UART_USART2_RX_DMA     FW_DMA_PICK(UART_USART2_RX, DMA_ROUTE(1, 5, 4))
#endif
#ifndef UART_USART6_TX_DMA
#define UART_USART6_TX_DMA     FW_DMA_PICK(UART_USART6_TX, DMA_ROUTE(2, 7, 5))
#endif
#ifndef UART_USART6_RX_DMA
#define UART_USART6_RX_DMA     FW_DMA_PICK(UART_USART6_RX, DMA_ROUTE(2, 1, 5))
#endif
#ifndef SPI_SPI1_TX_DMA
#define SPI_SPI1_TX_DMA        FW_DMA_PICK(SPI_SPI1_TX, DMA_ROUTE(2, 3, 3))
#endif
#ifndef SPI_SPI1_RX_DMA
#define SPI_SPI1_RX_DMA        FW_DMA_PICK(SPI_SPI1_RX, DMA_ROUTE(2, 2, 3))
#endif
#ifndef SPI_SPI2_TX_DMA
#define SPI_SPI2_TX_DMA        FW_DMA_PICK(SPI_SPI2_TX, DMA_ROUTE(1, 4, 0))
#endif
#ifndef SPI_SPI2_RX_DMA
#define SPI_SPI2_RX_DMA        FW_DMA_PICK(SPI_SPI2_RX, DMA_ROUTE(1, 3, 0))
#endif
#ifndef ADC_ADC1_DMA
#define ADC_ADC1_DMA           FW_DMA_PICK(ADC_ADC1, DMA_ROUTE(2, 0, 0))
#endif
/* I2C1 routes: stream and channel from ST's STM32CubeF4 example
 * Projects/STM32F4-Discovery/Examples/I2C/I2C_TwoBoards_ComDMA (main.h: TX DMA1_Stream6,
 * RX DMA1_Stream5, both DMA_CHANNEL_1). No source for I2C2: define its routes yourself. */
#ifndef I2C_I2C1_TX_DMA
#define I2C_I2C1_TX_DMA FW_DMA_PICK(I2C_I2C1_TX, DMA_ROUTE(1, 6, 1))
#endif
#ifndef I2C_I2C1_RX_DMA
#define I2C_I2C1_RX_DMA FW_DMA_PICK(I2C_I2C1_RX, DMA_ROUTE(1, 5, 1))
#endif
/* For CFG_DMA_USES (dma.h): every route above. */
#define CHIP_DMA_NAMES(X) \
    X(UART_USART1_TX) X(UART_USART1_RX) X(UART_USART2_TX) \
    X(UART_USART2_RX) X(UART_USART6_TX) X(UART_USART6_RX) \
    X(SPI_SPI1_TX) X(SPI_SPI1_RX) X(SPI_SPI2_TX) \
    X(SPI_SPI2_RX) X(ADC_ADC1) \
    X(I2C_I2C1_TX) X(I2C_I2C1_RX)

/* EXTI lines ------------------------------------------------------------ */
#define SYSCFG_CLK_ENABLE()                        \
    do {                                           \
        RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;      \
        (void)RCC->APB2ENR;                        \
    } while (0)
#define EXTI_LINE_IRQN(line)                                 \
    ((line) < 5u    ? (IRQn_Type)(EXTI0_IRQn + (int)(line))  \
     : (line) < 10u ? EXTI9_5_IRQn                           \
                    : EXTI15_10_IRQn)
#define EXTI_VECTORS(X)              \
    X(EXTI0_IRQHandler, 0u, 0u)      \
    X(EXTI1_IRQHandler, 1u, 1u)      \
    X(EXTI2_IRQHandler, 2u, 2u)      \
    X(EXTI3_IRQHandler, 3u, 3u)      \
    X(EXTI4_IRQHandler, 4u, 4u)      \
    X(EXTI9_5_IRQHandler, 5u, 9u)    \
    X(EXTI15_10_IRQHandler, 10u, 15u)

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

/* I2S: SPI2 (and SPI3, which has no SPI stem here yet) have an I2S mode. Its
 * clock comes from PLLI2S, which has the main PLL's input and PLLM:
 *   I2S clock = (source / CFG_PLL_M) * CFG_I2S_PLL_N / CFG_I2S_PLL_R.
 * The default, 2 MHz * 192 / 5 = 76.8 MHz, is exact for the 48 kHz family
 * (8, 16, 32, 48, 96 kHz) and within 1 % of 44.1 kHz. i2s.h refuses a rate
 * the clock cannot make. DMA routes are SPI2's: the I2S shares them. */
#define FW_I2S_VERSION 1
#define CHIP_HAS_I2S   1
#ifndef CFG_I2S_PLL_N
#define CFG_I2S_PLL_N 192u
#endif
#ifndef CFG_I2S_PLL_R
#define CFG_I2S_PLL_R 5u
#endif
#define CHIP_I2S_CLK_HZ ((CLK_PLL_REF_HZ * CFG_I2S_PLL_N) / CFG_I2S_PLL_R)
FW_STATIC_ASSERT(CFG_I2S_PLL_N >= 50u && CFG_I2S_PLL_N <= 432u, "CFG_I2S_PLL_N out of range 50..432");
FW_STATIC_ASSERT(CFG_I2S_PLL_R >= 2u && CFG_I2S_PLL_R <= 7u, "CFG_I2S_PLL_R out of range 2..7");
FW_STATIC_ASSERT(CLK_PLL_REF_HZ * CFG_I2S_PLL_N >= CHIP_VCO_MIN &&
                     CLK_PLL_REF_HZ * CFG_I2S_PLL_N <= CHIP_VCO_MAX,
                 "PLLI2S VCO out of range: adjust CFG_I2S_PLL_N");
void chip_i2s_pll_start(void); /* rcc.c */

#define I2S_I2S2_REG          SPI2
#define I2S_I2S2_CLK_ENABLE() (CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_SPI2EN), chip_i2s_pll_start())
#define I2S_I2S2_CLK_HZ       CHIP_I2S_CLK_HZ
#define I2S_I2S2_TX_DMA       SPI_SPI2_TX_DMA
#define I2S_I2S2_RX_DMA       SPI_SPI2_RX_DMA

/* I2C instances --------------------------------------------------------- */
#define I2C_I2C1_REG          I2C1
#define I2C_I2C1_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_I2C1EN)
#define I2C_I2C1_CLK_HZ       APB1_HZ
#define I2C_I2C1_IRQN         I2C1_EV_IRQn
#define I2C_I2C1_ISR          I2C1_EV_IRQHandler
#define I2C_I2C1_ER_IRQN      I2C1_ER_IRQn
#define I2C_I2C1_ER_ISR       I2C1_ER_IRQHandler

#define I2C_I2C2_REG          I2C2
#define I2C_I2C2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_I2C2EN)
#define I2C_I2C2_CLK_HZ       APB1_HZ
#define I2C_I2C2_IRQN         I2C2_EV_IRQn
#define I2C_I2C2_ISR          I2C2_EV_IRQHandler
#define I2C_I2C2_ER_IRQN      I2C2_ER_IRQn
#define I2C_I2C2_ER_ISR       I2C2_ER_IRQHandler

#define I2C_VECTORS(X) X(I2C_I2C1) X(I2C_I2C2)
#define CHIP_I2C_SPLIT_IRQ 1 /* separate event and error interrupt lines */

/* timer instances ------------------------------------------------------- */
/* Every timer below, for the driver's interrupt handlers. */
#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM2) X(TIM_TIM3) X(TIM_TIM4)

#define TIM_TIM1_REG          TIM1
#define TIM_TIM1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_TIM1EN)
#define TIM_TIM1_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM1_IRQN         TIM1_UP_TIM10_IRQn
#define TIM_TIM1_ISR          TIM1_UP_TIM10_IRQHandler

#define TIM_TIM2_REG          TIM2
#define TIM_TIM2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_TIM2EN)
#define TIM_TIM2_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM2_IRQN         TIM2_IRQn
#define TIM_TIM2_ISR          TIM2_IRQHandler

#define TIM_TIM3_REG          TIM3
#define TIM_TIM3_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_TIM3EN)
#define TIM_TIM3_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM3_IRQN         TIM3_IRQn
#define TIM_TIM3_ISR          TIM3_IRQHandler

#define TIM_TIM4_REG          TIM4
#define TIM_TIM4_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR, RCC_APB1ENR_TIM4EN)
#define TIM_TIM4_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM4_IRQN         TIM4_IRQn
#define TIM_TIM4_ISR          TIM4_IRQHandler

/* ADC instances --------------------------------------------------------- */
#define ADC_ADC1_REG          ADC1
#define ADC_ADC1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_ADC1EN)
#define ADC_ADC1_CLK_HZ       APB2_HZ

/* ------------------------------------------------------------------- USB --
 * Device only, drivers/usb_otg.c. The 48 MHz come from the PLL's Q output,
 * and USB's tolerance needs a crystal behind it (the HSI is not enough). */
#define FW_USB_VERSION    3
#define CHIP_USB_IRQN     OTG_FS_IRQn
#define CHIP_USB_ISR      OTG_FS_IRQHandler
#define CHIP_USB_CLOCK_OK                                                  \
    (CFG_CLK_SRC == CLK_SRC_HSE && CLK_USE_PLL && HCLK_HZ >= 32000000u &&  \
     CLK_VCO_HZ % CFG_PLL_Q == 0u && CLK_VCO_HZ / CFG_PLL_Q == 48000000u)
#define CHIP_USB_CLOCK_MSG \
    "USB needs CFG_CLK_SRC=CLK_SRC_HSE, a PLL with exactly 48 MHz on Q and HCLK >= 32 MHz"

static inline void chip_usb_enable(void)
{
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
}

/* ------------------------------------------------------------------- CRC -- */
#define FW_CRC_VERSION 1
#define CRC_CLK_ENABLE()            \
    do {                            \
        RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN; \
        (void)RCC->AHB1ENR;        \
    } while (0)

/* ------------------------------------------------------------------- RTC --
 * Wake-up timer on EXTI line 22. */
#define FW_RTC_VERSION 1
#define CHIP_RTC_IRQN     RTC_WKUP_IRQn
#define CHIP_RTC_ISR      RTC_WKUP_IRQHandler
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
#define CHIP_RTC_EXTI_ENABLE() (EXTI->RTSR |= 1u << 22, EXTI->IMR |= 1u << 22)
#define CHIP_RTC_EXTI_CLEAR()  (EXTI->PR = 1u << 22)
/* Alarm A has its own vector and EXTI line 17 (RM0368 EXTI table: RTC Alarm). */
#define CHIP_RTC_ALARM_IRQN          RTC_Alarm_IRQn
#define CHIP_RTC_ALARM_ISR           RTC_Alarm_IRQHandler
#define CHIP_RTC_ALARM_EXTI_ENABLE() (EXTI->RTSR |= 1u << 17, EXTI->IMR |= 1u << 17)
#define CHIP_RTC_ALARM_EXTI_CLEAR()  (EXTI->PR = 1u << 17)

#endif
