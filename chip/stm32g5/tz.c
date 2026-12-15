/* chip/stm32g5/tz.c - TrustZone setup for STM32G5 (secure image only).
 *
 * Same three mechanisms as the L5 (see chip/stm32l5/tz.c), different registers:
 *   - SRAM block security is GTZC MPCBB SECCFGR[] (a set bit = secure), not VCTR[].
 *   - G5 has three SRAMs with one MPCBB each (SRAM1 32 KB, SRAM2 64 KB,
 *     SRAM3 16 KB), contiguous from 0x20000000 (secure alias 0x30000000), so
 *     TZ_S_RAM is a plain byte count that may span them.
 *   - Flash watermarks (FLASH_SECWMxR) and TZEN (FLASH_OPTSR2) are option
 *     bytes, set once by './fw provision-tz'.
 */
#include <arm_cmse.h>

#include "tz.h"
#include "tz_sram.h"

#if !defined(__ARM_FEATURE_CMSE) || __ARM_FEATURE_CMSE != 3
#error "tz.c belongs to the secure image (compile with -mcmse)"
#endif

#define SRAM_BLOCK 512u /* MPCBB granularity (RM0514 5.4.4); the L5's is 256 */

/* One MPCBB register covers 32 blocks = 16 KB: SRAM1 has 2 (64 blocks), SRAM2
 * 4 (128), SRAM3 1 (32). Only those exist, so an SRAM must be a whole number
 * of them. */
FW_STATIC_ASSERT(SRAM1_SIZE == 0x8000u && SRAM2_SIZE == 0x10000u && SRAM3_SIZE == 0x4000u,
                 "G5 SRAM sizes: the MPCBB register counts below are for 32/64/16 KB");
FW_STATIC_ASSERT(TZ_S_RAM % SRAM_BLOCK == 0, "TZ_S_RAM must be a multiple of 512 bytes (G5 MPCBB block)");
FW_STATIC_ASSERT(TZ_S_RAM <= SRAM1_SIZE + SRAM2_SIZE + SRAM3_SIZE, "secure RAM must fit in SRAM");
FW_STATIC_ASSERT(TZ_NSC % 32u == 0, "TZ_NSC must be a multiple of the 32-byte SAU granularity");
FW_STATIC_ASSERT(TZ_S_FLASH % FLASH_PAGE_SIZE == 0, "TZ_S_FLASH must be a multiple of the flash page");

/* Make the first TZ_S_RAM bytes (counted from the start of SRAM1) secure and
 * the rest non-secure. `first` is this SRAM's offset from the start of SRAM1;
 * only the SECCFGR registers this SRAM has are written. */
static void sram_partition(GTZC_MPCBB_TypeDef *mpcbb, uint32_t first, uint32_t size)
{
    for (uint32_t r = 0; r < TZ_MPCBB_REGS(size, SRAM_BLOCK); r++) {
        mpcbb->SECCFGR[r] = tz_mpcbb_word(first, size, SRAM_BLOCK, TZ_S_RAM, r);
    }
}

void tz_init(void)
{
    /* 1. SAU, SecureFault, non-secure FPU access (core/tz_m33.c). */
    tz_cpu_init();

    /* 2a. SRAM blocks. The MPCBBs sit behind the SRAM clocks. */
    RCC->AHB1ENR |= RCC_AHB1ENR_TZSC1EN | RCC_AHB1ENR_SRAM1EN | RCC_AHB1ENR_SRAM2EN |
                    RCC_AHB1ENR_SRAM3EN;
    (void)RCC->AHB1ENR;
    sram_partition(GTZC1_MPCBB1, 0, SRAM1_SIZE);
    sram_partition(GTZC1_MPCBB2, SRAM1_SIZE, SRAM2_SIZE);
    sram_partition(GTZC1_MPCBB3, SRAM1_SIZE + SRAM2_SIZE, SRAM3_SIZE);

    /* 2b/2c. NS pins and interrupts. Peripherals reset to non-secure (TZSC),
     * as do RCC and PWR (SECCFGR reset 0), so the NS image can enable clocks. */
    tz_release_board();

    __DSB();
    __ISB();
}
