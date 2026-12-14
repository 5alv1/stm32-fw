/* chip/stm32l5/tz.c - TrustZone setup for STM32L5 (secure image only).
 *
 * Three independent mechanisms must agree for the non-secure world to run:
 *   1. SAU (in the Cortex-M33, core/tz_m33.c): which addresses the CPU treats
 *      as NS / NSC.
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

static void sram_set_nonsecure(GTZC_MPCBB_TypeDef *mpcbb, uint32_t first_block, uint32_t blocks)
{
    for (uint32_t b = first_block; b < blocks; b++) {
        mpcbb->VCTR[b / 32u] &= ~(1u << (b % 32u));
    }
}

void tz_init(void)
{
    /* 1. SAU, SecureFault, non-secure FPU access (core/tz_m33.c). */
    tz_cpu_init();

    /* 2a. SRAM blocks: reset value is all-secure once TZEN=1. */
    RCC->AHB1ENR |= RCC_AHB1ENR_GTZCEN;
    (void)RCC->AHB1ENR;
    sram_set_nonsecure(GTZC_MPCBB1, TZ_S_RAM / SRAM_BLOCK, SRAM1_SIZE / SRAM_BLOCK);
    sram_set_nonsecure(GTZC_MPCBB2, 0, SRAM2_SIZE / SRAM_BLOCK);

    /* 2b/2c. NS pins and interrupts. Peripherals reset to non-secure (TZSC). */
    tz_release_board();

    /* 2d. The RTC is the exception: secure after reset (SMCR.DECPROT = 0).
     * Hand all of it over, so rtc.h works in the non-secure image. */
    CHIP_RTC_UNLOCK_BACKUP();
    RTC->SMCR = RTC_SMCR_DECPROT | RTC_SMCR_INITDPROT | RTC_SMCR_CALDPROT | RTC_SMCR_TSDPROT |
                RTC_SMCR_WUTDPROT | RTC_SMCR_ALRADPROT | RTC_SMCR_ALRBDPROT;

    __DSB();
    __ISB();
}
