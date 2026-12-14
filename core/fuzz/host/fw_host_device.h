/* fw_host_device.h - stands in for the CMSIS device header in rehosted builds:
 * peripherals are plain memory, core intrinsics do nothing. */
#ifndef FW_HOST_DEVICE_H
#define FW_HOST_DEVICE_H

#include <stdint.h>

typedef struct {
    volatile uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR, AFR[2], SECCFGR;
} GPIO_TypeDef;
typedef struct {
    volatile uint32_t CR1, SR, CCR1;
} TIM_TypeDef;
typedef struct {
    volatile uint32_t unused;
} USART_TypeDef, SPI_TypeDef, I2C_TypeDef, ADC_TypeDef;

extern GPIO_TypeDef fw_host_gpio[9];
extern TIM_TypeDef fw_host_tim[6];
extern USART_TypeDef fw_host_usart[4];
extern SPI_TypeDef fw_host_spi[2];
extern I2C_TypeDef fw_host_i2c[2];
extern ADC_TypeDef fw_host_adc[1];

#define GPIOA   (&fw_host_gpio[0])
#define GPIOB   (&fw_host_gpio[1])
#define TIM1    (&fw_host_tim[0])
#define TIM2    (&fw_host_tim[1])
#define TIM3    (&fw_host_tim[2])
#define TIM6    (&fw_host_tim[3])
#define TIM14   (&fw_host_tim[4])
#define TIM16   (&fw_host_tim[5])
#define USART1  (&fw_host_usart[0])
#define USART2  (&fw_host_usart[1])
#define USART3  (&fw_host_usart[2])
#define LPUART1 (&fw_host_usart[3])
#define SPI1    (&fw_host_spi[0])
#define SPI2    (&fw_host_spi[1])
#define I2C1    (&fw_host_i2c[0])
#define I2C2    (&fw_host_i2c[1])
#define ADC1    (&fw_host_adc[0])

#define TIM_SR_UIF 1u
#define I2C_TIMINGR_SCLL_Pos   0u
#define I2C_TIMINGR_SCLH_Pos   8u
#define I2C_TIMINGR_SDADEL_Pos 16u
#define I2C_TIMINGR_SCLDEL_Pos 20u
#define I2C_TIMINGR_PRESC_Pos  28u

typedef int IRQn_Type;
#define __NVIC_PRIO_BITS 4u
static inline void NVIC_SetPriority(IRQn_Type n, uint32_t p) { (void)n; (void)p; }
static inline void NVIC_EnableIRQ(IRQn_Type n) { (void)n; }
static inline void NVIC_DisableIRQ(IRQn_Type n) { (void)n; }
static inline void __disable_irq(void) {}
static inline void __enable_irq(void) {}
static inline uint32_t __get_PRIMASK(void) { return 0; }
static inline void __set_PRIMASK(uint32_t v) { (void)v; }
static inline void __WFI(void) {}
static inline void __NOP(void) {}
static inline void __DSB(void) {}
static inline void __ISB(void) {}

typedef struct {
    volatile uint32_t CR;
} DAC_TypeDef;
extern DAC_TypeDef fw_host_dac[1];
#define DAC1 (&fw_host_dac[0])

#endif
