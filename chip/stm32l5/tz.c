/* chip/stm32l5/tz.c - TrustZone setup for STM32L5 (secure image only).
 *
 * Three independent mechanisms must agree for the non-secure world to run:
 *   1. SAU (in the Cortex-M33): which addresses the CPU treats as NS / NSC.
 *   2. GTZC (in the STM32): which SRAM blocks and peripherals the bus lets
 *      non-secure masters touch. GPIO pins have their own SECCFGR bits.
 *   3. Flash watermarks (option bytes, set once by './fw provision-tz'):
 *      which flash pages are secure. The CPU cannot change these at runtime.
 */
#include <arm_cmse.h>

#include "gpio.h"
#include "tz.h"

#if !defined(__ARM_FEATURE_CMSE) || __ARM_FEATURE_CMSE != 3
#error "tz.c belongs to the secure image (compile with -mcmse)"
#endif

#define SRAM_BLOCK 256u /* MPCBB granularity */

FW_STATIC_ASSERT(TZ_S_RAM % SRAM_BLOCK == 0, "TZ_S_RAM must be a multiple of 256 bytes");
FW_STATIC_ASSERT(TZ_S_RAM <= SRAM1_SIZE, "secure RAM must fit in SRAM1");
FW_STATIC_ASSERT(TZ_NSC % 32u == 0 && TZ_S_FLASH % 0x800u == 0, "TZ region alignment");

volatile uint32_t tz_fault_sfsr, tz_fault_sfar;

static void sau_region(uint32_t n, uint32_t start, uint32_t end_incl, bool nsc)
{
    SAU->RNR = n;
    SAU->RBAR = start & SAU_RBAR_BADDR_Msk;
    SAU->RLAR = (end_incl & SAU_RLAR_LADDR_Msk) | (nsc ? SAU_RLAR_NSC_Msk : 0u) | SAU_RLAR_ENABLE_Msk;
}

static void sram_set_nonsecure(GTZC_MPCBB_TypeDef *mpcbb, uint32_t first_block, uint32_t blocks)
{
    for (uint32_t b = first_block; b < blocks; b++) {
        mpcbb->VCTR[b / 32u] &= ~(1u << (b % 32u));
    }
}

#define TZ_PIN_RELEASE(name, port, n, mode, otype, pull, speed, af, world) \
    if (FW_WORLD_##world == FW_WORLD_NS) {                                 \
        GPIO_CLK_ENABLE(PIN_##name >> 4);                                  \
        gpio_port(PIN_##name)->SECCFGR &= ~(1u << (PIN_##name & 15u));     \
    }

#define TZ_IRQ_TO_NS(irqn) NVIC_SetTargetState(irqn);

void tz_init(void)
{
    /* 1. SAU. Everything not covered by a region stays secure. */
    sau_region(0, TZ_NS_FLASH_ORG, TZ_NS_FLASH_ORG + TZ_NS_FLASH_LEN - 1u, false);
    sau_region(1, TZ_NSC_ORG, TZ_NSC_ORG + TZ_NSC - 1u, true);
    sau_region(2, TZ_NS_RAM_ORG, TZ_NS_RAM_ORG + TZ_NS_RAM_LEN - 1u, false);
    sau_region(3, PERIPH_BASE_NS, PERIPH_BASE_NS + 0x0FFFFFFFu, false);
    SAU->CTRL = SAU_CTRL_ENABLE_Msk;

    SCB->SHCSR |= SCB_SHCSR_SECUREFAULTENA_Msk;
    /* Let the non-secure world use the FPU (CP10/CP11). */
    SCB->NSACR |= (3u << SCB_NSACR_CP10_Pos);

    /* 2a. SRAM blocks: reset value is all-secure once TZEN=1. */
    RCC->AHB1ENR |= RCC_AHB1ENR_GTZCEN;
    (void)RCC->AHB1ENR;
    sram_set_nonsecure(GTZC_MPCBB1, TZ_S_RAM / SRAM_BLOCK, SRAM1_SIZE / SRAM_BLOCK);
    sram_set_nonsecure(GTZC_MPCBB2, 0, SRAM2_SIZE / SRAM_BLOCK);

    /* 2b. Pins marked NS in BOARD_PINS: GPIO SECCFGR resets to all-secure. */
    BOARD_PINS(TZ_PIN_RELEASE)

    /* 2c. Peripherals are non-secure after reset (TZSC); interrupts are not. */
#ifdef BOARD_TZ_NS_IRQS
    BOARD_TZ_NS_IRQS(TZ_IRQ_TO_NS)
#endif

    __DSB();
    __ISB();
}

typedef void __attribute__((cmse_nonsecure_call)) ns_entry_t(void);

void tz_start_nonsecure(void)
{
    const uint32_t *ns_vectors = (const uint32_t *)TZ_NS_FLASH_ORG;

    SCB_NS->VTOR = TZ_NS_FLASH_ORG;
    __TZ_set_MSP_NS(ns_vectors[0]);
    ns_entry_t *ns_reset = (ns_entry_t *)cmse_nsfptr_create(ns_vectors[1]);
    ns_reset();
    for (;;) {
    }
}

/* Non-secure code touched secure memory or called past a gateway. */
void SecureFault_Handler(void)
{
    tz_fault_sfsr = SAU->SFSR;
    tz_fault_sfar = SAU->SFAR;
    for (;;) {
    }
}
