/* chip/stm32l5/chip.h - STM32L5 family facts and clock-tree derivation.
 *
 * PLL: M (1..16), N (8..86), R (2,4,6,8). Reset clock is MSI at 4 MHz.
 * Voltage range 1 covers 80 MHz; above that range 0, up to 110 MHz.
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
#define CHIP_RESET_HZ    4000000u /* MSI range 6 */
#define CHIP_HSI_HZ      16000000u
#define CHIP_MSI_HZ      4000000u
#define CHIP_SYSCLK_MAX  110000000u /* range 0 */
#define CHIP_APB_MAX     110000000u
#define CHIP_VCO_MIN     64000000u
#define CHIP_VCO_MAX     344000000u

/* ----------------------------------------------------------- clock tree -- */
#if CFG_CLK_SRC == CLK_SRC_HSE
#if BOARD_HSE_HZ == 0
#error "STM32L5: CFG_CLK_SRC=CLK_SRC_HSE but this board has no HSE (BOARD_HSE_HZ is 0)"
#endif
#define CLK_SRC_HZ BOARD_HSE_HZ
#elif CFG_CLK_SRC == CLK_SRC_HSI
#define CLK_SRC_HZ CHIP_HSI_HZ
#elif CFG_CLK_SRC == CLK_SRC_MSI
#define CLK_SRC_HZ CHIP_MSI_HZ
#else
#error "STM32L5: CFG_CLK_SRC must be CLK_SRC_HSI, CLK_SRC_HSE or CLK_SRC_MSI"
#endif

#define CLK_USE_PLL (CFG_SYSCLK_HZ != CLK_SRC_HZ)

#ifndef CFG_PLL_M
#define CFG_PLL_M (CLK_SRC_HZ / 4000000u) /* 4 MHz PLL input */
#endif
#define CLK_PLL_REF_HZ (CLK_SRC_HZ / CFG_PLL_M)
#ifndef CFG_PLL_R
#define CFG_PLL_R CLK_EVEN_DIV_FOR_VCO(CFG_SYSCLK_HZ, CHIP_VCO_MIN)
#endif
#define CFG_PLL_N  (CFG_SYSCLK_HZ / 1000u * CFG_PLL_R / (CLK_PLL_REF_HZ / 1000u))
#define CLK_VCO_HZ (CLK_PLL_REF_HZ * CFG_PLL_N)

#define SYSCLK_HZ   CFG_SYSCLK_HZ
#define HCLK_HZ     SYSCLK_HZ
#define APB1_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB2_DIV    CLK_BUS_DIV(HCLK_HZ, CHIP_APB_MAX)
#define APB1_HZ     (HCLK_HZ / APB1_DIV)
#define APB2_HZ     (HCLK_HZ / APB2_DIV)
#define APB1_TIM_HZ CLK_TIM_HZ(APB1_HZ, APB1_DIV)
#define APB2_TIM_HZ CLK_TIM_HZ(APB2_HZ, APB2_DIV)

/* Range 2 (reset default) is limited to 26 MHz, range 1 to 80 MHz. */
#define CLK_NEEDS_RANGE0 (HCLK_HZ > 80000000u)
#define CLK_NEEDS_RANGE1 (HCLK_HZ > 26000000u)
/* Ranges 0 and 1: one wait state per 20 MHz. Range 2 has its own, tighter
 * limits: 0 up to 8 MHz, 1 up to 16, 2 up to 26 (stm32l5xx_hal_rcc.c). */
#define CLK_FLASH_WS                                                          \
    (CLK_NEEDS_RANGE1 ? (HCLK_HZ - 1u) / 20000000u                            \
     : HCLK_HZ <= 8000000u ? 0u : HCLK_HZ <= 16000000u ? 1u : 2u)

FW_STATIC_ASSERT(SYSCLK_HZ <= CHIP_SYSCLK_MAX, "STM32L5: SYSCLK above 110 MHz");
#if CLK_USE_PLL
FW_STATIC_ASSERT(CFG_PLL_M >= 1u && CFG_PLL_M <= 16u, "PLLM out of range 1..16");
FW_STATIC_ASSERT(CLK_PLL_REF_HZ >= 4000000u && CLK_PLL_REF_HZ <= 16000000u, "PLL input out of 4-16 MHz");
FW_STATIC_ASSERT(CFG_PLL_N >= 8u && CFG_PLL_N <= 86u, "PLLN out of range 8..86");
FW_STATIC_ASSERT(CLK_VCO_HZ >= CHIP_VCO_MIN && CLK_VCO_HZ <= CHIP_VCO_MAX, "PLL VCO out of range");
FW_STATIC_ASSERT(CLK_NEEDS_RANGE1 || CLK_VCO_HZ <= 128000000u,
                 "PLL VCO above 128 MHz, the limit in voltage range 2 (up to 26 MHz): lower CFG_PLL_R");
FW_STATIC_ASSERT(CFG_PLL_R == 2u || CFG_PLL_R == 4u || CFG_PLL_R == 6u || CFG_PLL_R == 8u,
                 "CFG_PLL_R must be 2, 4, 6 or 8 (RCC_PLLCFGR.PLLR)");
FW_STATIC_ASSERT(CLK_VCO_HZ / CFG_PLL_R == CFG_SYSCLK_HZ, "CFG_SYSCLK_HZ not reachable exactly");
#endif

/* TrustZone: factory data (package, ADC calibration, unique ID, flash size),
 * opened to the non-secure world by core/tz_m33.c. ST's partition template
 * opens 0x0BF90000..0x0BFA8FFF, which also holds the bootloader and the OTP. */
#define CHIP_TZ_NS_FACTORY_BASE PACKAGE_BASE /* 0x0BFA0500 */
#define CHIP_TZ_NS_FACTORY_SIZE 0x100u

/* Set a peripheral clock-enable bit and read the register back: ST's errata ask
 * for a delay after enabling a peripheral clock before the peripheral is used.
 * An expression, as some drivers use the enable macros inside one. */
#define CHIP_RCC_ENABLE(reg, bits) ((void)(RCC->reg |= (bits)), (void)RCC->reg)

/* -------------------------------------------------------- clock enables -- */
#define GPIO_CLK_ENABLE(port_idx)         \
    do {                                  \
        RCC->AHB2ENR |= 1u << (port_idx); \
        (void)RCC->AHB2ENR;               \
    } while (0)

/* ES0448 2.2.19: a reset at a bad moment can leave the SRAM state machine upset;
 * the first access afterwards repairs it, but if that is a write, it is lost.
 * The workaround is a dummy read of each 32 KB SRAM instance in use, first of
 * all (core/startup.c). With TrustZone the secure image reads all of FW_RAM_SIZE
 * through the secure alias (secure code may read the non-secure blocks too,
 * and everything is secure from reset until tz_init); the non-secure image
 * starts after that and has nothing to do. */
#if FW_WORLD == FW_WORLD_NS
#define CHIP_RESET_SRAM_TOUCH() ((void)0)
#else
#define CHIP_RESET_SRAM_BASE (FW_WORLD == FW_WORLD_S ? 0x30000000u : 0x20000000u)
#define CHIP_RESET_SRAM_TOUCH()                                                          \
    do {                                                                                 \
        for (uint32_t off_ = 0u; off_ < (uint32_t)FW_RAM_SIZE; off_ += 0x8000u) {        \
            (void)*(volatile uint32_t *)(uintptr_t)(CHIP_RESET_SRAM_BASE + off_);        \
        }                                                                                \
        (void)*(volatile uint32_t *)(uintptr_t)(CHIP_RESET_SRAM_BASE + FW_RAM_SIZE - 4u); \
    } while (0)
#endif

/* ------------------------------------------------------ UART instances -- */
#define UART_USART1_REG          USART1
#define UART_USART1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_USART1EN)
#define UART_USART1_CLK_HZ       APB2_HZ
#define UART_USART1_IRQN         USART1_IRQn
#define UART_USART1_ISR          USART1_IRQHandler
#define UART_USART1_BRR_MUL      1u

#define UART_USART2_REG          USART2
#define UART_USART2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_USART2EN)
#define UART_USART2_CLK_HZ       APB1_HZ
#define UART_USART2_IRQN         USART2_IRQn
#define UART_USART2_ISR          USART2_IRQHandler
#define UART_USART2_BRR_MUL      1u

#define UART_USART3_REG          USART3
#define UART_USART3_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_USART3EN)
#define UART_USART3_CLK_HZ       APB1_HZ
#define UART_USART3_IRQN         USART3_IRQn
#define UART_USART3_ISR          USART3_IRQHandler
#define UART_USART3_BRR_MUL      1u

/* LPUART: BRR = 256 * f_ck / baud, kernel clock = PCLK1 after reset. */
#define UART_LPUART1_REG          LPUART1
#define UART_LPUART1_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR2, RCC_APB1ENR2_LPUART1EN)
#define UART_LPUART1_CLK_HZ       APB1_HZ
#define UART_LPUART1_IRQN         LPUART1_IRQn
#define UART_LPUART1_ISR          LPUART1_IRQHandler
#define UART_LPUART1_BRR_MUL      256u

/* Every instance above, for the driver's receive interrupt handlers. */
#define UART_VECTORS(X) X(UART_USART1) X(UART_USART2) X(UART_USART3) X(UART_LPUART1)

/* low-power modes (power.h) ---------------------------------------------- */
#define CHIP_PWR_CLK_ENABLE()          \
    do {                               \
        RCC->APB1ENR1 |= RCC_APB1ENR1_PWREN; \
        (void)RCC->APB1ENR1;              \
    } while (0)
/* The wake-up clock needs no more flash wait states than the PLL's. */
#define CHIP_PWR_BEFORE_STOP()    ((void)0)
/* RCC has no say here: PWR_CR1.LPMS picks the mode (Stop 2, or Standby). */
#define CHIP_PWR_SET_STOP()       (PWR->CR1 = (PWR->CR1 & ~PWR_CR1_LPMS) | 2u)
#define CHIP_PWR_SET_STANDBY()    (PWR->CR1 = (PWR->CR1 & ~PWR_CR1_LPMS) | 3u)
#define CHIP_PWR_CLEAR_WAKEUP()   (PWR->SCR = PWR_SCR_CWUF | PWR_SCR_CSBF)
#define CHIP_PWR_WOKE_STANDBY()   ((PWR->SR1 & PWR_SR1_SBF) != 0u)
#define CHIP_PWR_CLEAR_STANDBY()  (PWR->SCR = PWR_SCR_CSBF)
/* Bit n-1 stands for pin WKUPn. */
#define CHIP_WAKEUP_PINS          0x1Fu
#define CHIP_PWR_WAKEUP_ENABLE(m) (PWR->CR3 |= (uint32_t)(m))
#define CHIP_PWR_WAKEUP_DISABLE(m) (PWR->CR3 &= ~(uint32_t)(m))

/* flash (flash.h) ------------------------------------------------------- */
#define FW_FLASH_VERSION 3
#define CHIP_FLASH_WRITE_SIZE 8u
/* FLASH_ACR has no instruction-cache bits here (the L5's ICACHE is a separate
 * peripheral that this firmware does not enable). */
#define CHIP_FLASH_CACHE_FLUSH() ((void)0)
/* Erase and programming need voltage range 0 or 1 (RM0438 6.3.5, 8.2.x), and the
 * chip starts in range 2, which clock_init() leaves only above 26 MHz. Called
 * when the flash is unlocked: moves range 2 to range 1 and stays there (a
 * later switch back would only cost a second wait). Runs in the non-secure
 * image too: VOS is writable there unless RCC_SECCFGR.CKSYSSEC is set (then
 * the write is ignored and VOS reads 0, so nothing is attempted). */
#define CHIP_FLASH_PREPARE() chip_flash_prepare()
static inline void chip_flash_prepare(void)
{
    RCC->APB1ENR1 |= RCC_APB1ENR1_PWREN;
    (void)RCC->APB1ENR1;
    if ((PWR->CR1 & PWR_CR1_VOS) == (2u << PWR_CR1_VOS_Pos)) { /* 2 = range 2 */
        PWR->CR1 = (PWR->CR1 & ~PWR_CR1_VOS) | (1u << PWR_CR1_VOS_Pos);
        while (PWR->SR2 & PWR_SR2_VOSF) {
        }
    }
}
#define CHIP_FLASH_KEYR  FLASH->NSKEYR
#define CHIP_FLASH_SR    FLASH->NSSR
#define CHIP_FLASH_CR    FLASH->NSCR
#define CHIP_FLASH_LOCK  FLASH_NSCR_NSLOCK
#define CHIP_FLASH_PG    FLASH_NSCR_NSPG
#define CHIP_FLASH_PER   FLASH_NSCR_NSPER
#define CHIP_FLASH_STRT  FLASH_NSCR_NSSTRT
#define CHIP_FLASH_BUSY  FLASH_NSSR_NSBSY
#define CHIP_FLASH_ERRORS                                                            \
    (FLASH_NSSR_NSOPERR | FLASH_NSSR_NSPROGERR | FLASH_NSSR_NSWRPERR |               \
     FLASH_NSSR_NSPGAERR | FLASH_NSSR_NSSIZERR | FLASH_NSSR_NSPGSERR)
#define CHIP_FLASH_PAGE_FIELDS (FLASH_NSCR_NSPNB | FLASH_NSCR_NSBKER)
/* Dual bank (DBANK option, the default): two banks of 2 KB pages. Single bank:
 * 4 KB pages. */
#define CHIP_FLASH_DBANK() ((FLASH->OPTR & FLASH_OPTR_DBANK) != 0u)
#define CHIP_FLASH_PAGE_SIZE() (CHIP_FLASH_DBANK() ? 2048u : 4096u)
#define CHIP_FLASH_PAGE_SEL(off)                                                     \
    (CHIP_FLASH_DBANK()                                                              \
         ? ((((off) % (FW_FLASH_SIZE / 2u)) / 2048u) << FLASH_NSCR_NSPNB_Pos) |      \
               ((off) >= FW_FLASH_SIZE / 2u ? FLASH_NSCR_NSBKER : 0u)                \
         : ((off) / 4096u) << FLASH_NSCR_NSPNB_Pos)

/* DMA (dma.h) ----------------------------------------------------------- */
#define FW_DMA_VERSION 1
#define CHIP_DMA(ctrl)         ((ctrl) == 1u ? DMA1 : DMA2)
#define CHIP_DMA_CHANNEL(ctrl, ch)                                        \
    ((DMA_Channel_TypeDef *)(uintptr_t)(((ctrl) == 1u ? DMA1_Channel1_BASE \
                                                      : DMA2_Channel1_BASE) + \
                                        0x14u * ((ch) - 1u)))
#define CHIP_DMA_CMAR(ch)      ((ch)->CM0AR)
#define CHIP_DMA_CLK_ENABLE(ctrl)                                                  \
    do {                                                                           \
        RCC->AHB1ENR |= RCC_AHB1ENR_DMAMUX1EN |                                    \
                        ((ctrl) == 1u ? RCC_AHB1ENR_DMA1EN : RCC_AHB1ENR_DMA2EN);  \
        (void)RCC->AHB1ENR;                                                        \
    } while (0)
/* DMAMUX channels 0..7 feed DMA1, 8..15 DMA2. */
#define CHIP_DMA_SELECT(ctrl, ch, req) \
    ((DMAMUX1_Channel0 + ((ctrl) - 1u) * 8u + ((ch) - 1u))->CCR = (req))
#define CHIP_DMA_IRQN(ctrl, ch) \
    ((IRQn_Type)((int)((ctrl) == 1u ? DMA1_Channel1_IRQn : DMA2_Channel1_IRQn) + (int)(ch) - 1))
#define DMA_VECTORS(X)                                                                    \
    X(DMA1_Channel1_IRQHandler, 1u, 1u, 1u) X(DMA1_Channel2_IRQHandler, 1u, 2u, 2u)       \
    X(DMA1_Channel3_IRQHandler, 1u, 3u, 3u) X(DMA1_Channel4_IRQHandler, 1u, 4u, 4u)       \
    X(DMA1_Channel5_IRQHandler, 1u, 5u, 5u) X(DMA1_Channel6_IRQHandler, 1u, 6u, 6u)       \
    X(DMA1_Channel7_IRQHandler, 1u, 7u, 7u) X(DMA1_Channel8_IRQHandler, 1u, 8u, 8u)       \
    X(DMA2_Channel1_IRQHandler, 2u, 1u, 1u) X(DMA2_Channel2_IRQHandler, 2u, 2u, 2u)       \
    X(DMA2_Channel3_IRQHandler, 2u, 3u, 3u) X(DMA2_Channel4_IRQHandler, 2u, 4u, 4u)       \
    X(DMA2_Channel5_IRQHandler, 2u, 5u, 5u) X(DMA2_Channel6_IRQHandler, 2u, 6u, 6u)       \
    X(DMA2_Channel7_IRQHandler, 2u, 7u, 7u) X(DMA2_Channel8_IRQHandler, 2u, 8u, 8u)
/* Routes (request numbers from ST's stm32l5xx_ll_dmamux.h). */
#ifndef UART_USART1_TX_DMA
#define UART_USART1_TX_DMA     FW_DMA_PICK(UART_USART1_TX, DMA_ROUTE(1, 6, 26))
#endif
#ifndef UART_USART1_RX_DMA
#define UART_USART1_RX_DMA     FW_DMA_PICK(UART_USART1_RX, DMA_ROUTE(1, 7, 25))
#endif
#ifndef UART_USART2_TX_DMA
#define UART_USART2_TX_DMA     FW_DMA_PICK(UART_USART2_TX, DMA_ROUTE(2, 1, 28))
#endif
#ifndef UART_USART2_RX_DMA
#define UART_USART2_RX_DMA     FW_DMA_PICK(UART_USART2_RX, DMA_ROUTE(2, 2, 27))
#endif
#ifndef UART_USART3_TX_DMA
#define UART_USART3_TX_DMA     FW_DMA_PICK(UART_USART3_TX, DMA_ROUTE(2, 3, 30))
#endif
#ifndef UART_USART3_RX_DMA
#define UART_USART3_RX_DMA     FW_DMA_PICK(UART_USART3_RX, DMA_ROUTE(2, 4, 29))
#endif
#ifndef UART_LPUART1_TX_DMA
#define UART_LPUART1_TX_DMA    FW_DMA_PICK(UART_LPUART1_TX, DMA_ROUTE(2, 5, 36))
#endif
#ifndef UART_LPUART1_RX_DMA
#define UART_LPUART1_RX_DMA    FW_DMA_PICK(UART_LPUART1_RX, DMA_ROUTE(2, 6, 35))
#endif
#ifndef SPI_SPI1_TX_DMA
#define SPI_SPI1_TX_DMA        FW_DMA_PICK(SPI_SPI1_TX, DMA_ROUTE(1, 3, 12))
#endif
#ifndef SPI_SPI1_RX_DMA
#define SPI_SPI1_RX_DMA        FW_DMA_PICK(SPI_SPI1_RX, DMA_ROUTE(1, 2, 11))
#endif
#ifndef SPI_SPI2_TX_DMA
#define SPI_SPI2_TX_DMA        FW_DMA_PICK(SPI_SPI2_TX, DMA_ROUTE(1, 5, 14))
#endif
#ifndef SPI_SPI2_RX_DMA
#define SPI_SPI2_RX_DMA        FW_DMA_PICK(SPI_SPI2_RX, DMA_ROUTE(1, 4, 13))
#endif
#ifndef ADC_ADC1_DMA
#define ADC_ADC1_DMA           FW_DMA_PICK(ADC_ADC1, DMA_ROUTE(1, 1, 5))
#endif
/* DAC1 requests: LL_DMAMUX_REQ_DAC1_CH1/2 = 7, 8 (stm32l5xx_ll_dmamux.h). */
#ifndef DAC_DAC1_CH1_DMA
#define DAC_DAC1_CH1_DMA       FW_DMA_PICK(DAC_DAC1_CH1, DMA_ROUTE(2, 7, 7))
#endif
#ifndef DAC_DAC1_CH2_DMA
#define DAC_DAC1_CH2_DMA       FW_DMA_PICK(DAC_DAC1_CH2, DMA_ROUTE(2, 8, 8))
#endif
/* I2C routes: request numbers from ST's stm32l5xx_ll_dmamux.h (LL_DMAMUX_REQ_I2Cx_RX/TX =
 * 17, 18, 19, 20). The channels are free to choose with CFG_DMA_USES. */
#ifndef I2C_I2C1_TX_DMA
#define I2C_I2C1_TX_DMA FW_DMA_PICK(I2C_I2C1_TX, DMA_ROUTE(2, 7, 18))
#endif
#ifndef I2C_I2C1_RX_DMA
#define I2C_I2C1_RX_DMA FW_DMA_PICK(I2C_I2C1_RX, DMA_ROUTE(2, 8, 17))
#endif
#ifndef I2C_I2C2_TX_DMA
#define I2C_I2C2_TX_DMA FW_DMA_PICK(I2C_I2C2_TX, DMA_ROUTE(1, 8, 20))
#endif
#ifndef I2C_I2C2_RX_DMA
#define I2C_I2C2_RX_DMA FW_DMA_PICK(I2C_I2C2_RX, DMA_ROUTE(2, 8, 19))
#endif
/* For CFG_DMA_USES (dma.h): every route above, and where a channel is free to choose. */
#define CHIP_DMA_NAMES(X) \
    X(UART_USART1_TX) X(UART_USART1_RX) X(UART_USART2_TX) \
    X(UART_USART2_RX) X(UART_USART3_TX) X(UART_USART3_RX) \
    X(UART_LPUART1_TX) X(UART_LPUART1_RX) X(SPI_SPI1_TX) \
    X(SPI_SPI1_RX) X(SPI_SPI2_TX) X(SPI_SPI2_RX) \
    X(ADC_ADC1) X(DAC_DAC1_CH1) X(DAC_DAC1_CH2) X(I2C_I2C1_TX) X(I2C_I2C1_RX) X(I2C_I2C2_TX) X(I2C_I2C2_RX)
#define CHIP_DMA_COUNT        16u
#define CHIP_DMA_AUTO_CTRL(k) (1u + (k) / 8u)
#define CHIP_DMA_AUTO_CH(k)   (1u + (k) % 8u)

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
#define SPI_SPI2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_SPI2EN)
#define SPI_SPI2_CLK_HZ       APB1_HZ
#define SPI_SPI2_IRQN       SPI2_IRQn
#define SPI_SPI2_ISR        SPI2_IRQHandler

/* Every instance above, for spi_irq.c's interrupt handlers. */
#define SPI_VECTORS(X) X(SPI_SPI1) X(SPI_SPI2)

/* I2C instances --------------------------------------------------------- */
#define I2C_I2C1_REG          I2C1
#define I2C_I2C1_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_I2C1EN)
#define I2C_I2C1_CLK_HZ       APB1_HZ
#define I2C_I2C1_IRQN         I2C1_EV_IRQn
#define I2C_I2C1_ISR          I2C1_EV_IRQHandler
#define I2C_I2C1_ER_IRQN      I2C1_ER_IRQn
#define I2C_I2C1_ER_ISR       I2C1_ER_IRQHandler

#define I2C_I2C2_REG          I2C2
#define I2C_I2C2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_I2C2EN)
#define I2C_I2C2_CLK_HZ       APB1_HZ
#define I2C_I2C2_IRQN         I2C2_EV_IRQn
#define I2C_I2C2_ISR          I2C2_EV_IRQHandler
#define I2C_I2C2_ER_IRQN      I2C2_ER_IRQn
#define I2C_I2C2_ER_ISR       I2C2_ER_IRQHandler

#define I2C_VECTORS(X) X(I2C_I2C1) X(I2C_I2C2)
#define CHIP_I2C_SPLIT_IRQ 1 /* separate event and error interrupt lines */

/* timer instances ------------------------------------------------------- */
/* Every timer below, for the driver's interrupt handlers. */
#define TIM_VECTORS(X) X(TIM_TIM1) X(TIM_TIM2) X(TIM_TIM3) X(TIM_TIM6)

#define TIM_TIM1_REG          TIM1
#define TIM_TIM1_CLK_ENABLE() CHIP_RCC_ENABLE(APB2ENR, RCC_APB2ENR_TIM1EN)
#define TIM_TIM1_CLK_HZ       APB2_TIM_HZ
#define TIM_TIM1_IRQN         TIM1_UP_IRQn
#define TIM_TIM1_ISR          TIM1_UP_IRQHandler

#define TIM_TIM2_REG          TIM2
#define TIM_TIM2_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_TIM2EN)
#define TIM_TIM2_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM2_IRQN         TIM2_IRQn
#define TIM_TIM2_ISR          TIM2_IRQHandler

#define TIM_TIM3_REG          TIM3
#define TIM_TIM3_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_TIM3EN)
#define TIM_TIM3_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM3_IRQN         TIM3_IRQn
#define TIM_TIM3_ISR          TIM3_IRQHandler

#define TIM_TIM6_REG          TIM6
#define TIM_TIM6_CLK_ENABLE() CHIP_RCC_ENABLE(APB1ENR1, RCC_APB1ENR1_TIM6EN)
#define TIM_TIM6_CLK_HZ       APB1_TIM_HZ
#define TIM_TIM6_IRQN         TIM6_IRQn
#define TIM_TIM6_ISR          TIM6_IRQHandler

/* ADC instances --------------------------------------------------------- */
#define ADC_ADC1_REG          ADC1
#define ADC_ADC1_CLK_ENABLE() CHIP_RCC_ENABLE(AHB2ENR, RCC_AHB2ENR_ADCEN)
#define ADC_ADC1_CLK_HZ       HCLK_HZ

/* Synchronous ADC clock HCLK / 4, so no RCC kernel-clock mux is needed. */
#define ADC_CLOCK_SETUP() (ADC12_COMMON->CCR |= ADC_CCR_CKMODE)
#define ADC_PRESELECT(adc, ch) ((void)(adc), (void)(ch))
/* A conversion more than 1 ms after the previous one, or after calibration,
 * can be wrong: convert twice and keep the second (ES0448 2.6.7). */
#define CHIP_ADC_DISCARD_FIRST
/* Continuous conversions, requests that never stop, newest value wins. */
#define ADC_CFG_STREAM (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG | ADC_CFGR_CONT | ADC_CFGR_OVRMOD)
#define ADC_STREAM_ON(a)  ((a)->CFGR |= ADC_CFG_STREAM)
#define ADC_STREAM_OFF(a) ((a)->CFGR &= ~ADC_CFG_STREAM)

/* ------------------------------------------------------------------- USB --
 * Device only, drivers/usb_fs.c. 48 MHz from HSI48, trimmed by the CRS to the
 * host's start-of-frame packets (CLK48MSEL = 0, the reset value). The packet
 * memory needs APB1 at 10 MHz or more. There is no USB in voltage range 2
 * (datasheet DS12737, "modes overview" table), which the chip starts in and
 * clock_init() only leaves above 26 MHz. */
#define FW_USB_VERSION    1
#define CHIP_USB_IRQN     USB_FS_IRQn
#define CHIP_USB_ISR      USB_FS_IRQHandler
#define CHIP_USB_CLOCK_OK (CLK_NEEDS_RANGE1 && APB1_HZ >= 10000000u)
#define CHIP_USB_CLOCK_MSG \
    "USB needs HCLK above 26 MHz (voltage range 0 or 1) and APB1 at 10 MHz or more"

static inline void chip_usb_enable(void)
{
    RCC->APB1ENR1 |= RCC_APB1ENR1_PWREN;
    (void)RCC->APB1ENR1;
    PWR->CR2 |= PWR_CR2_USV; /* VDDUSB is there */
    RCC->CRRCR |= RCC_CRRCR_HSI48ON;
    while (!(RCC->CRRCR & RCC_CRRCR_HSI48RDY)) {
    }
    RCC->CCIPR1 &= ~RCC_CCIPR1_CLK48MSEL;
    RCC->APB1ENR1 |= RCC_APB1ENR1_CRSEN;
    (void)RCC->APB1ENR1;
    CRS->CR |= CRS_CR_AUTOTRIMEN | CRS_CR_CEN;
    RCC->APB1ENR2 |= RCC_APB1ENR2_USBFSEN;
    (void)RCC->APB1ENR2;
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
/* No RNG in voltage range 2, the reset value, which clock_init() only leaves
 * above 26 MHz (datasheet DS12737, "modes overview": "All except USB_FS, RNG"). */
#define CHIP_RNG_CLOCK_OK CLK_NEEDS_RANGE1
#define CHIP_RNG_CLOCK_MSG "the RNG needs HCLK above 26 MHz (voltage range 0 or 1)"
/* ST's NIST SP 800-90B values (AN4230), from HAL_RNG_Init in
 * stm32l5xx_hal_rng.c: RNG_CRCFG, and RNG_HTCFG written to HTCR right after
 * the magic number that opens it. */
#define CHIP_RNG_CR 0x00F00D00u
#define CHIP_RNG_WRITE_TESTS()        \
    do {                              \
        RNG->HTCR = 0x17590ABCu;      \
        RNG->HTCR = 0x0000A2B3u;      \
    } while (0)
/* Kernel clock: HSI48 (CLK48MSEL = 0, shared with USB). Entering Stop clears
 * HSI48ON (RM0438). */
#define CHIP_RNG_KERNEL_ON() (RCC->CRRCR & RCC_CRRCR_HSI48ON)
#define RNG_CLK_ENABLE()                              \
    do {                                              \
        RCC->CRRCR |= RCC_CRRCR_HSI48ON;              \
        while (!(RCC->CRRCR & RCC_CRRCR_HSI48RDY)) {  \
        }                                             \
        RCC->CCIPR1 &= ~RCC_CCIPR1_CLK48MSEL;         \
        RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;            \
        (void)RCC->AHB2ENR;                           \
    } while (0)

#define FW_DAC_VERSION 1
#define DAC_DAC1_REG      DAC1
#define DAC_DAC1_CHANNELS 2u
/* CR.HFSEL: needed above 80 MHz on the bus. */
#define CHIP_DAC_CR_HFSEL (HCLK_HZ > 80000000u ? DAC_CR_HFSEL : 0u)
#define DAC_DAC1_CLK_ENABLE()                   \
    do {                                        \
        RCC->APB1ENR1 |= RCC_APB1ENR1_DAC1EN;   \
        (void)RCC->APB1ENR1;                    \
    } while (0)
/* CR.TSEL codes of the timers' TRGO (LL_DAC_TRIG_EXT_*_TRGO, stm32l5xx_ll_dac.h). */
#define DAC_TRIG_TIM_TIM1 1u
#define DAC_TRIG_TIM_TIM2 2u
#define DAC_TRIG_TIM_TIM6 5u

/* ------------------------------------------------------------------- RTC --
 * Its EXTI line (17) is direct and unmasked from reset. */
#define FW_RTC_VERSION 2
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
        RCC->APB1ENR1 |= RCC_APB1ENR1_PWREN | RCC_APB1ENR1_RTCAPBEN; \
        (void)RCC->APB1ENR1;               \
        PWR->CR1 |= PWR_CR1_DBP;           \
        while (!(PWR->CR1 & PWR_CR1_DBP)) { \
        }                                  \
    } while (0)
/* With TrustZone the non-secure world may not be able to reach the RTC bits of
 * RCC_BDCR after a backup domain reset (seen on an L552), so only the secure
 * image's tz_init() may do one. */
#define CHIP_RTC_CAN_RESET (FW_WORLD == FW_WORLD_ANY)
#define CHIP_RTC_EXTI_ENABLE() ((void)0)
#define CHIP_RTC_EXTI_CLEAR()  ((void)0)

/* ------------------------------------------------------------------ HASH -- */
#define FW_HASH_VERSION 1
#define HASH_CLK_ENABLE()                     \
    do {                                      \
        RCC->AHB2ENR |= RCC_AHB2ENR_HASHEN;    \
        (void)RCC->AHB2ENR;                    \
    } while (0)
/* Word i of the result. */
#define CHIP_HASH_DIGEST(i) (HASH_DIGEST->HR[i])

/* ---------------------------------------------- TrustZone: TZSC security bits --
 * <stem>_TZSEC(op) = op(SECCFGR register, <NAME> of GTZC_CFGRn_<NAME>_Msk): what
 * the secure image does for a stem in BOARD_TZ_S_PERIPHS (include/tz_periph.h).
 * The name stays unexpanded (the device header defines USART1 and the like as
 * macros), so it must only reach CHIP_TZSC_SECURE through ##. */
#define CHIP_TZSC_SECURE(reg, name) \
    (GTZC_TZSC->SECCFGR##reg |= GTZC_CFGR##reg##_##name##_Msk)
#define UART_USART1_TZSEC(op) op(2, USART1)
#define UART_USART2_TZSEC(op) op(1, USART2)
#define UART_USART3_TZSEC(op) op(1, USART3)
#define UART_LPUART1_TZSEC(op) op(1, LPUART1)
#define SPI_SPI1_TZSEC(op) op(1, SPI1)
#define SPI_SPI2_TZSEC(op) op(1, SPI2)
#define I2C_I2C1_TZSEC(op) op(1, I2C1)
#define I2C_I2C2_TZSEC(op) op(1, I2C2)
#define TIM_TIM1_TZSEC(op) op(1, TIM1)
#define TIM_TIM2_TZSEC(op) op(1, TIM2)
#define TIM_TIM3_TZSEC(op) op(1, TIM3)
#define TIM_TIM6_TZSEC(op) op(1, TIM6)
#define ADC_ADC1_TZSEC(op) op(2, ADC)
#define DAC_DAC1_TZSEC(op) op(1, DAC1)
/* Units without a driver stem. */
#define PERIPH_RNG_REG     RNG
#define PERIPH_RNG_TZSEC(op) op(2, RNG)
#define PERIPH_HASH_REG    HASH
#define PERIPH_HASH_TZSEC(op) op(2, HASH)
#define PERIPH_CRC_REG     CRC
#define PERIPH_CRC_TZSEC(op) op(2, CRC)
#define PERIPH_IWDG_REG    IWDG
#define PERIPH_IWDG_TZSEC(op) op(1, IWDG)
#define PERIPH_USB_REG     USB
#define PERIPH_USB_TZSEC(op) op(1, USBFS)

#endif
