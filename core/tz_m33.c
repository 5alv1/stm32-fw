/* core/tz_m33.c - Cortex-M33 TrustZone pieces shared by every TZ-capable
 * family (secure image only): the SAU, SecureFault, FPU access for the
 * non-secure world, and the jump into the non-secure image.
 *
 * What differs per family (SRAM/peripheral/flash security in the vendor's
 * GTZC and flash controller) lives in chip/<family>/tz.c, which calls
 * tz_cpu_init() from its tz_init().
 */
#include <arm_cmse.h>

#include "dma.h" /* CFG_TZ_NS_IRQS may name a route's interrupt */
#include "gpio.h"
#include "tz.h"
#include "tz_periph.h"

#if !defined(__ARM_FEATURE_CMSE) || __ARM_FEATURE_CMSE != 3
#error "tz_m33.c belongs to the secure image (compile with -mcmse)"
#endif

volatile uint32_t tz_fault_sfsr, tz_fault_sfar;

FW_STATIC_ASSERT(CHIP_TZ_NS_FACTORY_BASE % 32u == 0 && CHIP_TZ_NS_FACTORY_SIZE % 32u == 0,
                 "SAU regions are aligned to 32 bytes");

static void sau_region(uint32_t n, uint32_t start, uint32_t end_incl, bool nsc)
{
    SAU->RNR = n;
    SAU->RBAR = start & SAU_RBAR_BADDR_Msk;
    SAU->RLAR = (end_incl & SAU_RLAR_LADDR_Msk) | (nsc ? SAU_RLAR_NSC_Msk : 0u) | SAU_RLAR_ENABLE_Msk;
}

void tz_cpu_init(void)
{
    /* Everything not covered by a region stays secure. */
    /* To the end of flash, not TZ_NS_FLASH_LEN: that stops short of the pages
     * flash.h stores data in, which are the non-secure world's too. */
    sau_region(0, TZ_NS_FLASH_ORG, FW_FLASH_BASE + FW_FLASH_SIZE - 1u, false);
    sau_region(1, TZ_NSC_ORG, TZ_NSC_ORG + TZ_NSC - 1u, true);
    sau_region(2, TZ_NS_RAM_ORG, TZ_NS_RAM_ORG + TZ_NS_RAM_LEN - 1u, false);
    sau_region(3, PERIPH_BASE_NS, PERIPH_BASE_NS + 0x0FFFFFFFu, false);
    sau_region(4, CHIP_TZ_NS_FACTORY_BASE,
               CHIP_TZ_NS_FACTORY_BASE + CHIP_TZ_NS_FACTORY_SIZE - 1u, false);
    SAU->CTRL = SAU_CTRL_ENABLE_Msk;

    SCB->SHCSR |= SCB_SHCSR_SECUREFAULTENA_Msk;
    /* Let the non-secure world use the FPU (CP10/CP11). */
    SCB->NSACR |= (3u << SCB_NSACR_CP10_Pos);
}

/* Pins marked NS in BOARD_PINS: GPIO SECCFGR resets to all-secure once TZEN=1
 * (every TrustZone STM32 so far has this register per port). */
#define TZ_PIN_RELEASE(name, port, n, mode, otype, pull, speed, af, world) \
    if (FW_WORLD_##world == FW_WORLD_NS) {                                 \
        GPIO_CLK_ENABLE(PIN_##name >> 4);                                  \
        gpio_port(PIN_##name)->SECCFGR &= ~(1u << (PIN_##name & 15u));     \
    }

/* CFG_TZ_NS_PINS: released only, never configured. */
#define TZ_PIN_RELEASE_ONLY(port, n)                                       \
    GPIO_CLK_ENABLE(GPIO_PORT_IDX_##port);                                 \
    gpio_port(PIN(port, n))->SECCFGR &= ~(1u << (n));

/* NVIC lines reset to secure; tz_irq.h names the ones for the NS world. */
#define TZ_IRQ_TO_NS(irqn) NVIC_SetTargetState(irqn);

/* Peripherals reset to non-secure (TZSC); tz_periph.h names the secure ones. */
#define TZ_PERIPH_SECURE(stem) FW_XCAT(stem, _TZSEC)(CHIP_TZSC_SECURE);

void tz_release_board(void)
{
    BOARD_PINS(TZ_PIN_RELEASE)
    CFG_TZ_NS_PINS(TZ_PIN_RELEASE_ONLY)
    FW_TZ_NS_IRQS(TZ_IRQ_TO_NS)
    FW_TZ_S_PERIPHS(TZ_PERIPH_SECURE)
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
