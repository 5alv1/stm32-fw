/* startup.c - what runs between reset and main().
 *
 * The vector table itself is generated per chip (tools/gen_vectors.py) into
 * build/<board>/<image>/vectors.c. Its slot 1 points here.
 */
#include "fw.h"

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);

int main(void);

/* Set by Default_Handler (generated vectors.c): the IRQ number that fired
 * without a handler, negative for core exceptions. */
volatile int32_t fw_unhandled_irq;

/* CMSIS code expects this symbol; clock_init() keeps it up to date. A TrustZone
 * non-secure image never calls that: the secure one has set the clocks up. */
#if FW_WORLD == FW_WORLD_NS
uint32_t SystemCoreClock = HCLK_HZ;
#else
uint32_t SystemCoreClock = CHIP_RESET_HZ;
#endif

__attribute__((weak)) void board_early_init(void) {}

/* A chip's errata may ask for something before the first RAM write. */
#ifndef CHIP_RESET_SRAM_TOUCH
#define CHIP_RESET_SRAM_TOUCH() ((void)0)
#endif

void Reset_Handler(void)
{
    /* First of all: before any write to RAM (L5, ES0448 2.2.19). The prologue
     * may already have pushed registers, which are never popped. */
    CHIP_RESET_SRAM_TOUCH();
#if defined(__ARM_FP)
    /* Hard-float code may use FPU registers from the first C statement on.
     * In a TrustZone non-secure image this works only because the secure
     * image already granted FPU access through SCB->NSACR. */
    SCB->CPACR |= (0xFu << 20);
    __DSB();
    __ISB();
#endif

    uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;) {
        *dst++ = *src++;
    }
    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0;
    }
    for (void (**fn)(void) = __init_array_start; fn < __init_array_end; fn++) {
        (*fn)();
    }

    main();
    for (;;) {
    }
}
