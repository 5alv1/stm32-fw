/* host_cmsis.h - force-included when drivers are built for the PC: stands in
 * for cmsis_compiler.h (which is Arm only), so the real device headers, with
 * their register layouts and bit names, can be used unchanged. */
#ifndef FW_HOST_CMSIS_H
#define FW_HOST_CMSIS_H

#define __CMSIS_COMPILER_H

#include <stdint.h>

#define __ASM                 __asm__
#define __INLINE              inline
#define __STATIC_INLINE       static inline
#define __STATIC_FORCEINLINE  static inline __attribute__((always_inline))
#define __NO_RETURN           __attribute__((noreturn))
#define __USED                __attribute__((used))
#define __WEAK                __attribute__((weak))
#define __PACKED              __attribute__((packed))
#define __PACKED_STRUCT       struct __attribute__((packed))
#define __ALIGNED(x)          __attribute__((aligned(x)))
#define __RESTRICT            __restrict
#define __COMPILER_BARRIER()  __asm__ volatile("" ::: "memory")

static inline void __NOP(void) {}
static inline void __DSB(void) { __COMPILER_BARRIER(); }
static inline void __ISB(void) { __COMPILER_BARRIER(); }
static inline void __DMB(void) { __COMPILER_BARRIER(); }
/* Tests look at what the driver set up when it went to sleep (sim.h). */
extern void (*sim_wfi)(void);
extern uint32_t sim_primask;
static inline void __WFI(void)
{
    if (sim_wfi) {
        sim_wfi();
    }
}
static inline void __WFE(void) {}
static inline void __SEV(void) {}
static inline void __enable_irq(void) { sim_primask = 0; }
static inline void __disable_irq(void) { sim_primask = 1; }
static inline uint32_t __get_PRIMASK(void) { return sim_primask; }
/* If set, runs when interrupts are unmasked: where a pending handler would. */
extern void (*sim_unmask)(void);
static inline void __set_PRIMASK(uint32_t v)
{
    sim_primask = v;
    if (!v && sim_unmask) {
        sim_unmask();
    }
}
static inline uint32_t __RBIT(uint32_t v) { return v; }
static inline uint8_t __CLZ(uint32_t v) { return v ? (uint8_t)__builtin_clz(v) : 32u; }

#endif
