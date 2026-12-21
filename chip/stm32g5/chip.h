/* chip/stm32g5/chip.h - STM32G5 family facts and clock-tree derivation.
 *
 * The chip resets on HSI at 64 MHz. Any other frequency goes through PLL1:
 * source / M (2..16 MHz) * N (VCO 128..560 MHz) / P (even) = SYSCLK, up to
 * 280 MHz. Voltage scale, wait states and programming delay follow from HCLK
 * (tables in ST's stm32g5xx_hal_rcc.h and stm32g5xx_ll_flash.h).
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

#define CHIP_SYSCLK_MAX  280000000u
#define CHIP_APB_MAX     140000000u
#define CHIP_ADC_MAX     80000000u
#define CHIP_VCO_MIN     128000000u
#define CHIP_VCO_MAX     560000000u

/* ----------------------------------------------------------- clock tree -- */
#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_HZ == 0
#error "STM32G5: CFG_CLK_SRC=CLK_SRC_HSE but this board has no HSE (BOARD_HSE_HZ is 0)"
#endif
#define CLK_SRC_HZ BOARD_HSE_HZ
#elif CFG_CLK_SRC == CLK_SRC_HSI
#define CLK_SRC_HZ CHIP_HSI_HZ
#else
#error "STM32G5: CFG_CLK_SRC must be CLK_SRC_HSI or CLK_SRC_HSE"
#endif

#define CLK_USE_PLL (CFG_SYSCLK_HZ != CLK_SRC_HZ)

#ifndef CFG_PLL_M
#define CFG_PLL_M (CLK_SRC_HZ >= 8000000u ? CLK_SRC_HZ / 8000000u : 1u) /* 8 MHz PLL input */
#endif
#define CLK_PLL_REF_HZ (CLK_SRC_HZ / (CFG_PLL_M))
#ifndef CFG_PLL_P
#define CFG_PLL_P CLK_EVEN_DIV_FOR_VCO(CFG_SYSCLK_HZ, CHIP_VCO_MIN)
#endif
#define CFG_PLL_N  (CFG_SYSCLK_HZ / 1000u * (CFG_PLL_P) / (CLK_PLL_REF_HZ / 1000u))
#define CLK_VCO_HZ (CLK_PLL_REF_HZ * CFG_PLL_N)

#define SYSCLK_HZ   CFG_SYSCLK_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB2_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB3_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB1_HZ     (HCLK_HZ / APB1_DIV)
#define APB2_HZ     (HCLK_HZ / APB2_DIV)
#define APB3_HZ     (HCLK_HZ / APB3_DIV)
#define APB1_TIM_HZ CLK_TIM_HZ(APB1_HZ, APB1_DIV)
#define APB2_TIM_HZ CLK_TIM_HZ(APB2_HZ, APB2_DIV)

/* Voltage scale: range 1 covers 220 MHz, above that range 0. Only raised when
 * the PLL is used; the reset range is enough for HSI and HSE. */
#define CLK_VOS_RANGE   (HCLK_HZ > 220000000u ? 0u : 1u)
/* One wait state per 34 MHz in range 1, per 42 MHz in range 0. */
#define CLK_FLASH_WS    ((HCLK_HZ - 1u) / (CLK_VOS_RANGE == 0u ? 42000000u : 34000000u))
/* FLASH_ACR.WRHIGHFREQ: the thresholds depend on the voltage range (RM0514
 * Table 39). */
#define CLK_FLASH_DELAY                                                  \
    (CLK_VOS_RANGE == 0u                                                 \
         ? (HCLK_HZ <= 84000000u ? 0u : HCLK_HZ <= 168000000u ? 1u        \
            : HCLK_HZ <= 252000000u ? 2u : 3u)                            \
         : (HCLK_HZ <= 68000000u ? 0u : HCLK_HZ <= 137000000u ? 1u        \
            : HCLK_HZ <= 205000000u ? 2u : 3u))
/* ADC kernel clock = HCLK / CLK_ADC_DIV (RCC_CCIPR5.ADCDIV). */
#define CLK_ADC_DIV     (HCLK_HZ <= CHIP_ADC_MAX ? 1u : HCLK_HZ <= 2u * CHIP_ADC_MAX ? 2u : 4u)

FW_STATIC_ASSERT(SYSCLK_HZ <= CHIP_SYSCLK_MAX, "STM32G5: SYSCLK above 280 MHz");
#if CLK_USE_PLL
FW_STATIC_ASSERT(CFG_PLL_M >= 1u && CFG_PLL_M <= 63u, "PLL1M out of range 1..63");
FW_STATIC_ASSERT(CLK_PLL_REF_HZ >= 2000000u,
                 "PLL1 input below 2 MHz needs PLL1VCOSEL=1 (RM0514 Table 116), which is not implemented: lower CFG_PLL_M");
FW_STATIC_ASSERT(CLK_PLL_REF_HZ <= 16000000u, "PLL input above 16 MHz: raise CFG_PLL_M");
FW_STATIC_ASSERT(CFG_PLL_P >= 2u && CFG_PLL_P <= 128u && CFG_PLL_P % 2u == 0u, "PLL1P must be even, 2..128");
FW_STATIC_ASSERT(CFG_PLL_N >= 4u && CFG_PLL_N <= 512u, "PLL1N out of range 4..512");
FW_STATIC_ASSERT(CLK_VCO_HZ >= CHIP_VCO_MIN && CLK_VCO_HZ <= CHIP_VCO_MAX, "PLL VCO out of range");
FW_STATIC_ASSERT(CLK_VCO_HZ / (CFG_PLL_P) == CFG_SYSCLK_HZ, "CFG_SYSCLK_HZ not reachable exactly");
#endif

/* TrustZone: factory data (unique ID, flash size, package, calibration),
 * opened to the non-secure world by core/tz_m33.c. The range is region 6 of
 * ST's partition template; the OTP below it stays secure. */
#define CHIP_TZ_NS_FACTORY_BASE UID_BASE /* 0x08FFF800 */
#define CHIP_TZ_NS_FACTORY_SIZE 0x100u

/* -------------------------------------------------------- clock enables -- */
/* Set a peripheral clock-enable bit and read the register back: ST's errata ask
 * for a delay after enabling a peripheral clock before the peripheral is used.
 * An expression, as some drivers use the enable macros inside one. */
#define CHIP_RCC_ENABLE(reg, bits) ((void)(RCC->reg |= (bits)), (void)RCC->reg)

/* GPIO enables start at bit 9 of AHB4ENR on G5 (GPIOAEN_Pos = 9). */
#define GPIO_CLK_ENABLE(port_idx)                                      \
    do {                                                               \
        RCC->AHB4ENR |= 1u << (RCC_AHB4ENR_GPIOAEN_Pos + (port_idx));  \
        (void)RCC->AHB4ENR;                                            \
    } while (0)

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG          USART1
#define UART_USART1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_USART1EN)
#define UART_USART1_CLK_HZ       APB2_HZ
#define UART_USART1_IRQN         USART1_IRQn
#define UART_USART1_ISR          USART1_IRQHandler
#define UART_USART1_BRR_MUL      1u

#define UART_USART2_REG          USART2
#define UART_USART2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_USART2EN)
#define UART_USART2_CLK_HZ       APB1_HZ
#define UART_USART2_IRQN         USART2_IRQn
#define UART_USART2_ISR          USART2_IRQHandler
#define UART_USART2_BRR_MUL      1u

/* LPUART1 sits on APB3; its kernel clock defaults to PCLK3 (LPUART1SEL = 0). */
#define UART_LPUART1_REG          LPUART1
#define UART_LPUART1_CLK_ENABLE() CHIP_RCC_ENABLE(APB3ENR, RCC_APB3ENR_LPUART1EN)
#define UART_LPUART1_CLK_HZ       APB3_HZ
#define UART_LPUART1_IRQN         LPUART1_IRQn
#define UART_LPUART1_ISR          LPUART1_IRQHandler
#define UART_LPUART1_BRR_MUL      256u

/* Every instance above, for the driver's receive interrupt handlers. */
#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2) X(UART_LPUART1)

/* low-power modes (power.h) ---------------------------------------------- */
#define CHIP_PWR_CLK_ENABLE()     ((void)0) /* PWR is always clocked */
/* At least two flash wait states: what HSI (64 MHz) needs in any voltage
 * range. A PLL setting of 34 MHz or less runs with none. */
static inline void chip_flash_for_hsi(void)
{
    if ((FLASH->ACR & FLASH_ACR_LATENCY) < (2u << FLASH_ACR_LATENCY_Pos)) {
        FLASH->ACR = (FLASH->ACR & ~FLASH_ACR_LATENCY) | (2u << FLASH_ACR_LATENCY_Pos);
        while ((FLASH->ACR & FLASH_ACR_LATENCY) != (2u << FLASH_ACR_LATENCY_Pos)) {
        }
    }
}
/* Stop wakes on HSI and runs from flash before clock_init() can act. */
#define CHIP_PWR_BEFORE_STOP()    chip_flash_for_hsi()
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
#define CHIP_PWR_WAKEUP_DISABLE(m) (PWR->WUCR &= ~(uint32_t)(m))

/* flash (flash.h) ------------------------------------------------------- */
#define FW_FLASH_VERSION 4
#define CHIP_FLASH_WRITE_SIZE 16u /* one ECC word */
#define CHIP_FLASH_PAGE_SIZE 0x2000u

/* DMA (dma.h) ----------------------------------------------------------- */
#define FW_DMA_VERSION 3
#define CHIP_DMA_CHANNEL(ctrl, ch)                                                    \
    ((DMA_Channel_TypeDef *)(uintptr_t)(((ctrl) == 1u ? GPDMA1_CH0_BASE : GPDMA2_CH0_BASE) + \
                                        0x80u * (ch)))
#define CHIP_DMA_CLK_ENABLE(ctrl)                                                     \
    do {                                                                              \
        RCC->AHB1ENR |= (ctrl) == 1u ? RCC_AHB1ENR_GPDMA1EN : RCC_AHB1ENR_GPDMA2EN;   \
        (void)RCC->AHB1ENR;                                                           \
    } while (0)
#define CHIP_DMA_IRQN(ctrl, ch) \
    ((IRQn_Type)((int)((ctrl) == 1u ? GPDMA1_CH0_IRQn : GPDMA2_CH0_IRQn) + (int)(ch)))
#define DMA_VECTORS(X) \
    X(GPDMA1_CH0_IRQHandler, 1u, 0u, 0u) X(GPDMA1_CH1_IRQHandler, 1u, 1u, 1u) \
    X(GPDMA1_CH2_IRQHandler, 1u, 2u, 2u) X(GPDMA1_CH3_IRQHandler, 1u, 3u, 3u) \
    X(GPDMA1_CH4_IRQHandler, 1u, 4u, 4u) X(GPDMA1_CH5_IRQHandler, 1u, 5u, 5u) \
    X(GPDMA1_CH6_IRQHandler, 1u, 6u, 6u) X(GPDMA1_CH7_IRQHandler, 1u, 7u, 7u) \
    X(GPDMA2_CH0_IRQHandler, 2u, 0u, 0u) X(GPDMA2_CH1_IRQHandler, 2u, 1u, 1u) \
    X(GPDMA2_CH2_IRQHandler, 2u, 2u, 2u) X(GPDMA2_CH3_IRQHandler, 2u, 3u, 3u) \
    X(GPDMA2_CH4_IRQHandler, 2u, 4u, 4u) X(GPDMA2_CH5_IRQHandler, 2u, 5u, 5u) \
    X(GPDMA2_CH6_IRQHandler, 2u, 6u, 6u) X(GPDMA2_CH7_IRQHandler, 2u, 7u, 7u)
/* Routes (request numbers from ST's stm32g5xx_ll_dma.h). */
#ifndef UART_USART1_TX_DMA
#define UART_USART1_TX_DMA     FW_DMA_PICK(UART_USART1_TX, DMA_ROUTE(1, 5, 22))
#endif
#ifndef UART_USART1_RX_DMA
#define UART_USART1_RX_DMA     FW_DMA_PICK(UART_USART1_RX, DMA_ROUTE(1, 6, 21))
#endif
#ifndef UART_USART2_TX_DMA
#define UART_USART2_TX_DMA     FW_DMA_PICK(UART_USART2_TX, DMA_ROUTE(2, 0, 24))
#endif
#ifndef UART_USART2_RX_DMA
#define UART_USART2_RX_DMA     FW_DMA_PICK(UART_USART2_RX, DMA_ROUTE(2, 1, 23))
#endif
#ifndef UART_LPUART1_TX_DMA
#define UART_LPUART1_TX_DMA    FW_DMA_PICK(UART_LPUART1_TX, DMA_ROUTE(2, 2, 46))
#endif
#ifndef UART_LPUART1_RX_DMA
#define UART_LPUART1_RX_DMA    FW_DMA_PICK(UART_LPUART1_RX, DMA_ROUTE(2, 3, 45))
#endif
#ifndef SPI_SPI1_TX_DMA
#define SPI_SPI1_TX_DMA        FW_DMA_PICK(SPI_SPI1_TX, DMA_ROUTE(1, 2, 7))
#endif
#ifndef SPI_SPI1_RX_DMA
#define SPI_SPI1_RX_DMA        FW_DMA_PICK(SPI_SPI1_RX, DMA_ROUTE(1, 1, 6))
#endif
#ifndef SPI_SPI2_TX_DMA
#define SPI_SPI2_TX_DMA        FW_DMA_PICK(SPI_SPI2_TX, DMA_ROUTE(1, 4, 9))
#endif
#ifndef SPI_SPI2_RX_DMA
#define SPI_SPI2_RX_DMA        FW_DMA_PICK(SPI_SPI2_RX, DMA_ROUTE(1, 3, 8))
#endif
#ifndef ADC_ADC1_DMA
#define ADC_ADC1_DMA           FW_DMA_PICK(ADC_ADC1, DMA_ROUTE(1, 0, 0))
#endif
/* DAC1 channel 1: LL_GPDMA1_REQUEST_DAC1_CH1 = 2 (stm32g5xx_ll_dma.h). */
#ifndef DAC_DAC1_CH1_DMA
#define DAC_DAC1_CH1_DMA       FW_DMA_PICK(DAC_DAC1_CH1, DMA_ROUTE(2, 4, 2))
#endif
/* I2C routes: request numbers from ST's stm32g5xx_ll_dma.h (stm32g5xx-drivers repo,
 * LL_GPDMA1_REQUEST_I2C1_RX/TX = 12, 13; I2C2 = 15, 16; the same on GPDMA2). The channels
 * are free to choose with CFG_DMA_USES. */
#ifndef I2C_I2C1_TX_DMA
#define I2C_I2C1_TX_DMA FW_DMA_PICK(I2C_I2C1_TX, DMA_ROUTE(2, 4, 13))
#endif
#ifndef I2C_I2C1_RX_DMA
#define I2C_I2C1_RX_DMA FW_DMA_PICK(I2C_I2C1_RX, DMA_ROUTE(2, 5, 12))
#endif
#ifndef I2C_I2C2_TX_DMA
#define I2C_I2C2_TX_DMA FW_DMA_PICK(I2C_I2C2_TX, DMA_ROUTE(2, 6, 16))
#endif
#ifndef I2C_I2C2_RX_DMA
#define I2C_I2C2_RX_DMA FW_DMA_PICK(I2C_I2C2_RX, DMA_ROUTE(2, 7, 15))
#endif
/* For CFG_DMA_USES (dma.h): every route above, and where a channel is free to choose. */
#define CHIP_DMA_NAMES(X) \
    X(UART_USART1_TX) X(UART_USART1_RX) X(UART_USART2_TX) \
    X(UART_USART2_RX) X(UART_LPUART1_TX) X(UART_LPUART1_RX) \
    X(SPI_SPI1_TX) X(SPI_SPI1_RX) X(SPI_SPI2_TX) \
    X(SPI_SPI2_RX) X(ADC_ADC1) X(DAC_DAC1_CH1) X(I2C_I2C1_TX) X(I2C_I2C1_RX) X(I2C_I2C2_TX) X(I2C_I2C2_RX)
#define CHIP_DMA_COUNT        16u
#define CHIP_DMA_AUTO_CTRL(k) (1u + (k) / 8u)
#define CHIP_DMA_AUTO_CH(k)   ((k) % 8u)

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
#define SPI_SPI1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_SPI1EN)
#define SPI_SPI1_CLK_HZ       APB2_HZ
#define SPI_SPI1_IRQN       SPI1_IRQn
#define SPI_SPI1_ISR        SPI1_IRQHandler

#define SPI_SPI2_REG          SPI2
#define SPI_SPI2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_SPI2EN)
#define SPI_SPI2_CLK_HZ       APB1_HZ
#define SPI_SPI2_IRQN       SPI2_IRQn
#define SPI_SPI2_ISR        SPI2_IRQHandler

/* Every instance above, for spi_irq.c's interrupt handlers. */
#define SPI_VECTORS(X) X(SPI_SPI1) X(SPI_SPI2)

/* I2S1 and I2S2 are the I2S mode of SPI1 and SPI2 (IS_I2S_ALL_INSTANCE in the
 * device header). The kernel clock is the SPI's: the bus clock until
 * RCC_CCIPR3 selects another one. DMA routes are the SPI's. */
#define FW_I2S_VERSION 2
#define CHIP_HAS_I2S   1
#define I2S_I2S1_REG          SPI_SPI1_REG
#define I2S_I2S1_CLK_ENABLE() SPI_SPI1_CLK_ENABLE()
#define I2S_I2S1_CLK_HZ       SPI_SPI1_CLK_HZ
#define I2S_I2S1_TX_DMA       SPI_SPI1_TX_DMA
#define I2S_I2S1_RX_DMA       SPI_SPI1_RX_DMA
#define I2S_I2S2_REG          SPI_SPI2_REG
#define I2S_I2S2_CLK_ENABLE() SPI_SPI2_CLK_ENABLE()
#define I2S_I2S2_CLK_HZ       SPI_SPI2_CLK_HZ
#define I2S_I2S2_TX_DMA       SPI_SPI2_TX_DMA
#define I2S_I2S2_RX_DMA       SPI_SPI2_RX_DMA

/* I2C instances --------------------------------------------------------- */
#define I2C_I2C1_REG          I2C1
#define I2C_I2C1_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_I2C1EN)
#define I2C_I2C1_CLK_HZ       APB1_HZ
#define I2C_I2C1_IRQN         I2C1_EV_IRQn
#define I2C_I2C1_ISR          I2C1_EV_IRQHandler
#define I2C_I2C1_ER_IRQN      I2C1_ERR_IRQn
#define I2C_I2C1_ER_ISR       I2C1_ERR_IRQHandler

#define I2C_I2C2_REG          I2C2
#define I2C_I2C2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_I2C2EN)
#define I2C_I2C2_CLK_HZ       APB1_HZ
#define I2C_I2C2_IRQN         I2C2_EV_IRQn
#define I2C_I2C2_ISR          I2C2_EV_IRQHandler
#define I2C_I2C2_ER_IRQN      I2C2_ERR_IRQn
#define I2C_I2C2_ER_ISR       I2C2_ERR_IRQHandler

#define I2C_VECTORS(X) X(I2C_I2C1) X(I2C_I2C2)
#define CHIP_I2C_SPLIT_IRQ 1 /* separate event and error interrupt lines */

/* timer instances ------------------------------------------------------- */
/* Every timer below, for the driver's interrupt handlers. */
#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM2) X(TIM_TIM3) X(TIM_TIM6)

#define TIM_TIM1_REG          TIM1
#define TIM_TIM1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_TIM1EN)
#define TIM_TIM1_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM1_IRQN         TIM1_UPD_IRQn
#define TIM_TIM1_ISR          TIM1_UPD_IRQHandler

#define TIM_TIM2_REG          TIM2
#define TIM_TIM2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_TIM2EN)
#define TIM_TIM2_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM2_IRQN         TIM2_IRQn
#define TIM_TIM2_ISR          TIM2_IRQHandler

#define TIM_TIM3_REG          TIM3
#define TIM_TIM3_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_TIM3EN)
#define TIM_TIM3_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM3_IRQN         TIM3_IRQn
#define TIM_TIM3_ISR          TIM3_IRQHandler

#define TIM_TIM6_REG          TIM6
#define TIM_TIM6_CLK_ENABLE() CHIP_RCC_ENABLE(APB1LENR, RCC_APB1LENR_TIM6EN)
#define TIM_TIM6_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM6_IRQN         TIM6_IRQn
#define TIM_TIM6_ISR          TIM6_IRQHandler

/* ADC instances --------------------------------------------------------- */
#define ADC_ADC1_REG          ADC1
#define ADC_ADC1_CLK_ENABLE() CHIP_RCC_ENABLE(AHB2ENR, RCC_AHB2ENR_ADC12EN)
#define ADC_ADC1_CLK_HZ       (HCLK_HZ / CLK_ADC_DIV)

/* The kernel clock is HCLK / CLK_ADC_DIV, set up by clock_init(). */
#define ADC_CLOCK_SETUP() ((void)0)
/* A channel must be preselected before it can be converted. */
#define ADC_PRESELECT(adc, ch) ((adc)->PCSEL |= 1u << (ch))
/* Continuous conversions, DMNGT = 3 (DMA requests that never stop), newest
 * value wins. */
#define ADC_CFG_STREAM (ADC_CFGR1_DMNGT | ADC_CFGR1_CONT | ADC_CFGR1_OVRMOD)
#define ADC_STREAM_ON(a)  ((a)->CFGR1 |= ADC_CFG_STREAM)
#define ADC_STREAM_OFF(a) ((a)->CFGR1 &= ~ADC_CFG_STREAM)

/* ------------------------------------------------------------------- USB --
 * Device only, drivers/usb_fs.c. 48 MHz from HSI48, trimmed by the CRS to the
 * host's start-of-frame packets (USBSEL = 0, the reset value). The packet
 * memory needs APB2 at 10 MHz or more. */
#define FW_USB_VERSION    2
#define CHIP_USB_IRQN     USB_DRD_FS_IRQn
#define CHIP_USB_ISR      USB_DRD_FS_IRQHandler
#define CHIP_USB_CLOCK_OK (APB2_HZ >= 10000000u)
#define CHIP_USB_CLOCK_MSG "USB needs APB2 at 10 MHz or more"

static inline void chip_usb_enable(void)
{
    PWR->USBSCR |= PWR_USBSCR_USB33SV; /* VDDUSB is there */
    RCC->CR |= RCC_CR_HSI48ON;
    while (!(RCC->CR & RCC_CR_HSI48RDY)) {
    }
    RCC->CCIPR4 &= ~RCC_CCIPR4_USBSEL;
    RCC->APB1LENR |= RCC_APB1LENR_CRSEN;
    (void)RCC->APB1LENR;
    CRS->CR |= CRS_CR_AUTOTRIMEN | CRS_CR_CEN;
    RCC->APB2ENR |= RCC_APB2ENR_USBEN;
    (void)RCC->APB2ENR;
}

/* ------------------------------------------------------------------- CRC -- */
#define FW_CRC_VERSION 2
#define CRC_CLK_ENABLE()            \
    do {                            \
        RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN; \
        (void)RCC->AHB1ENR;        \
    } while (0)

/* --------------------------------------------------------------- RNG, DAC -- */
#define FW_RNG_VERSION 1
/* ST's candidate NIST SP 800-90B values (device header; HAL2's
 * HAL_RNG_SetCandidateNISTConfig): the kernel clock divided by 32, all noise
 * sources, the matching health test limit. */
#define CHIP_RNG_CR RNG_CAND_NIST_CR_VALUE
#define CHIP_RNG_WRITE_TESTS()                        \
    do {                                              \
        RNG->NSCR = RNG_CAND_NIST_NSCR_VALUE;         \
        RNG->HTCR[0] = RNG_CAND_NIST_HTCR_VALUE;      \
    } while (0)
/* Kernel clock: HSI48. Entering Stop clears HSI48ON (RM0514). */
#define CHIP_RNG_KERNEL_ON() (RCC->CR & RCC_CR_HSI48ON)
#define RNG_CLK_ENABLE()                        \
    do {                                        \
        RCC->CR |= RCC_CR_HSI48ON;              \
        while (!(RCC->CR & RCC_CR_HSI48RDY)) {  \
        }                                       \
        RCC->AHB4ENR |= RCC_AHB4ENR_RNGEN;      \
        (void)RCC->AHB4ENR;                     \
    } while (0)

#define FW_DAC_VERSION 2
#define DAC_DAC1_REG      DAC1
#define DAC_DAC1_CHANNELS 1u
#define DAC_DAC1_CLK_ENABLE()                   \
    do {                                        \
        RCC->AHB2ENR |= RCC_AHB2ENR_DAC1EN;     \
        (void)RCC->AHB2ENR;                     \
    } while (0)
/* MCR.HFSEL (RM0514, "HFSEL description" table): 000 below 80 MHz, 001 from
 * 80 MHz, 010 from 160 MHz. The DAC kernel clock is HCLK here. */
#define CHIP_DAC_HFSEL_FOR(hz) \
    (((hz) >= 160000000u ? 2u : (hz) >= 80000000u ? 1u : 0u) << DAC_MCR_HFSEL_Pos)
#define CHIP_DAC_HFSEL CHIP_DAC_HFSEL_FOR(HCLK_HZ)
/* CR.TSEL codes of the timers' TRGO (LL_DAC_TRIGGER_*_TRGO, stm32g5xx_ll_dac.h). */
#define DAC_TRIG_TIM_TIM1 1u
#define DAC_TRIG_TIM_TIM6 2u

/* ------------------------------------------------------------------- RTC --
 * Oscillators and selection are all in RCC_RTCCR. Direct EXTI line. */
#define FW_RTC_VERSION 2
#define CHIP_RTC_IRQN     RTC_IRQn
#define CHIP_RTC_ISR      RTC_IRQHandler
#define CHIP_RTC_BDCR     RCC->RTCCR
#define CHIP_RTC_LSEON    RCC_RTCCR_LSEON
#define CHIP_RTC_LSERDY   RCC_RTCCR_LSERDY
#define CHIP_RTC_SEL_POS  RCC_RTCCR_RTCSEL_Pos
#define CHIP_RTC_SEL_MASK RCC_RTCCR_RTCSEL
#define CHIP_RTC_RTCEN    RCC_RTCCR_RTCEN
#define CHIP_RTC_BDRST    RCC_RTCCR_RTCDRST
#define CHIP_RTC_KEEP     (RCC_RTCCR_LSEON | RCC_RTCCR_LSEBYP | RCC_RTCCR_LSION) /* survives that reset */
#define CHIP_RTC_LSI_REG  RCC->RTCCR
#define CHIP_RTC_LSION    RCC_RTCCR_LSION
#define CHIP_RTC_LSIRDY   RCC_RTCCR_LSIRDY
/* Lets the backup domain (where the RTC lives) be written. */
#define CHIP_RTC_UNLOCK_BACKUP() \
    do {                               \
        RCC->APB3ENR |= RCC_APB3ENR_RTCAPBEN; \
        (void)RCC->APB3ENR;                \
        PWR->RTCCR |= PWR_RTCCR_DRTCP;     \
        while (!(PWR->RTCCR & PWR_RTCCR_DRTCP)) { \
        }                                  \
    } while (0)
#define CHIP_RTC_EXTI_ENABLE() ((void)0)
#define CHIP_RTC_EXTI_CLEAR()  ((void)0)

/* ------------------------------------------------------------------ HASH -- */
#define FW_HASH_VERSION 1
#define HASH_CLK_ENABLE()                     \
    do {                                      \
        RCC->AHB4ENR |= RCC_AHB4ENR_HASHEN;    \
        (void)RCC->AHB4ENR;                    \
    } while (0)
/* Word i of the result. */
#define CHIP_HASH_DIGEST(i) (HASH->HR[i])

/* ------------------------------------------------------------------- AES -- */
/* The AES unit (not SAES: that one is for secure keys and has its own clock
 * bit). Same register layout as the U5's, which ST's HAL drives. */
#define FW_AES_VERSION 1
#define AES_CLK_ENABLE() CHIP_RCC_ENABLE(AHB4ENR, RCC_AHB4ENR_AESEN)

/* ---------------------------------------------- TrustZone: TZSC security bits --
 * <stem>_TZSEC(op) = op(SECCFGR register, <NAME> of GTZC_CFGRn_<NAME>_Msk): what
 * the secure image does for a stem in BOARD_TZ_S_PERIPHS (include/tz_periph.h).
 * The name stays unexpanded (the device header defines USART1 and the like as
 * macros), so it must only reach CHIP_TZSC_SECURE through ##. */
#define CHIP_TZSC_SECURE(reg, name) \
    (GTZC1_TZSC1_PERIPH->SECCFGR[(reg)-1] |= GTZC_CFGR##reg##_##name##_Msk)
#define UART_USART1_TZSEC(op) op(2, USART1)
#define UART_USART2_TZSEC(op) op(1, USART2)
#define UART_LPUART1_TZSEC(op) op(2, LPUART1)
#define SPI_SPI1_TZSEC(op) op(2, SPI1)
#define SPI_SPI2_TZSEC(op) op(1, SPI2)
#define I2S_I2S1_TZSEC(op) SPI_SPI1_TZSEC(op)
#define I2S_I2S2_TZSEC(op) SPI_SPI2_TZSEC(op)
#define I2C_I2C1_TZSEC(op) op(1, I2C1)
#define I2C_I2C2_TZSEC(op) op(1, I2C2)
#define TIM_TIM1_TZSEC(op) op(2, TIM1)
#define TIM_TIM2_TZSEC(op) op(1, TIM2)
#define TIM_TIM3_TZSEC(op) op(1, TIM3)
#define TIM_TIM6_TZSEC(op) op(1, TIM6)
#define ADC_ADC1_TZSEC(op) op(3, ADC12)
#define DAC_DAC1_TZSEC(op) op(1, DAC1)
/* Units without a driver stem. */
#define PERIPH_RNG_REG     RNG
#define PERIPH_RNG_TZSEC(op) op(3, RNG)
#define PERIPH_HASH_REG    HASH
#define PERIPH_HASH_TZSEC(op) op(3, HASH)
#define PERIPH_AES_REG     AES
#define PERIPH_AES_TZSEC(op) op(3, AES)
#define PERIPH_CRC_REG     CRC
#define PERIPH_CRC_TZSEC(op) op(3, CRC)
#define PERIPH_IWDG_REG    IWDG
#define PERIPH_IWDG_TZSEC(op) op(1, IWDG)
#define PERIPH_USB_REG     USB
#define PERIPH_USB_TZSEC(op) op(2, USB)

#endif
