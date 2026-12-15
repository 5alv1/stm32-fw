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
#include "rtc.h"
#include "tz.h"

#if !defined(__ARM_FEATURE_CMSE) || __ARM_FEATURE_CMSE != 3
#error "tz.c belongs to the secure image (compile with -mcmse)"
#endif

/* 0: the RTC stays secure and untouched, and rtc.h does not work in the
 * non-secure image. */
#ifndef CFG_TZ_NS_RTC
#define CFG_TZ_NS_RTC 1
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

#if CFG_TZ_NS_RTC
/* Waits for an oscillator without millis(), which the secure image has not
 * started: several seconds at any clock, enough for a crystal. */
static void wait_ready(const volatile uint32_t *reg, uint32_t ready)
{
    for (uint32_t n = 0; n < 40000000u && !(*reg & ready); n++) {
    }
}

/* Starts CFG_RTC_CLOCK's oscillator. */
static bool start_oscillator(void)
{
#if CFG_RTC_CLOCK == RTC_CLK_LSE
    CHIP_RTC_BDCR |= CHIP_RTC_LSEON;
    wait_ready(&CHIP_RTC_BDCR, CHIP_RTC_LSERDY);
    return (CHIP_RTC_BDCR & CHIP_RTC_LSERDY) != 0u;
#else
    CHIP_RTC_LSI_REG |= CHIP_RTC_LSION;
    wait_ready(&CHIP_RTC_LSI_REG, CHIP_RTC_LSIRDY);
    return (CHIP_RTC_LSI_REG & CHIP_RTC_LSIRDY) != 0u;
#endif
}

/* Selects the RTC's clock and hands the RTC to the non-secure world.
 *
 * The selection has to happen here: in the boot in which the RTC is released or
 * the backup domain reset, the non-secure world can neither see nor change the
 * RTC bits of RCC_BDCR (L552). Another source than CFG_RTC_CLOCK is replaced
 * by a backup domain reset, as rtc_init() does without TrustZone. */
static void release_rtc(void)
{
    CHIP_RTC_UNLOCK_BACKUP();
    uint32_t wanted = (uint32_t)CFG_RTC_CLOCK << CHIP_RTC_SEL_POS;
    uint32_t selected = CHIP_RTC_BDCR & CHIP_RTC_SEL_MASK;
    /* Before any reset: a dead crystal must not cost the time. */
    if (selected != wanted && start_oscillator()) {
        if (selected != 0u) {
            uint32_t keep = CHIP_RTC_BDCR & CHIP_RTC_KEEP;
            CHIP_RTC_BDCR |= CHIP_RTC_BDRST;
            CHIP_RTC_BDCR &= ~CHIP_RTC_BDRST;
            CHIP_RTC_BDCR = keep;
        }
        if (selected == 0u || start_oscillator()) { /* the reset stopped it */
            CHIP_RTC_BDCR |= wanted;
        }
    }
    CHIP_RTC_BDCR |= CHIP_RTC_RTCEN;
    RTC->SMCR = RTC_SMCR_DECPROT | RTC_SMCR_INITDPROT | RTC_SMCR_CALDPROT | RTC_SMCR_TSDPROT |
                RTC_SMCR_WUTDPROT | RTC_SMCR_ALRADPROT | RTC_SMCR_ALRBDPROT;
    /* A secured TAMP hides the RTC's RCC bits too, and survives resets. */
    TAMP->SMCR = TAMP_SMCR_TAMPDPROT;
}
#endif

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

    /* 2d. RTC and TAMP keep their protection across resets, so an earlier
     * firmware may have left them secure; the clock is selected from here. */
#if CFG_TZ_NS_RTC
    release_rtc();
#endif

    __DSB();
    __ISB();
}
