/* sim.c - the address space and clock of the host driver tests (sim.h). */
#define _GNU_SOURCE
#include <string.h>
#include <sys/mman.h>

#include "sim.h"

#ifdef __APPLE__
/* What --defsym=_image_end=0x08004100 does on Linux (Mach-O prefixes C names with _). */
__asm__(".globl __image_end\n.set __image_end, 0x08004100\n");
#endif

void (*sim_hw)(void);
void (*sim_wfi)(void);
uint32_t sim_primask;
void (*sim_unmask)(void);
uint32_t SystemCoreClock = HCLK_HZ;

#ifdef MAP_FIXED_NOREPLACE
#define SIM_MAP_FLAGS (MAP_FIXED_NOREPLACE | MAP_NORESERVE)
#else /* macOS: the address is only a hint, and the result is checked below */
#define SIM_MAP_FLAGS 0
#endif

static void map(uintptr_t base, size_t size)
{
    if (mmap((void *)base, size, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | SIM_MAP_FLAGS, -1, 0) != (void *)base) {
        perror("sim: mmap");
        exit(1);
    }
}

__attribute__((constructor)) static void sim_init(void)
{
    map(0x08000000u, 0x00200000u);  /* flash, erased */
    memset((void *)(uintptr_t)0x08000000u, 0xFF, 0x00200000u);
    map(0x40000000u, 0x20000000u);  /* peripherals, both TrustZone aliases */
    map(0xE0000000u, 0x00100000u);  /* core: NVIC, SysTick, SCB */
}

uint32_t millis(void)
{
    static uint32_t now;
    if (sim_hw) {
        sim_hw();
    }
    /* As on the chip, the tick does not advance while interrupts are masked. */
    return sim_primask ? now : now++;
}

void Default_Handler(void)
{
    puts("sim: unhandled interrupt");
    exit(1);
}
