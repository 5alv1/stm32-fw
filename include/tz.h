/* tz.h - TrustZone partitioning, run by the secure image before it starts
 * the non-secure one. Every address comes from board.mk through the Makefile
 * (TZ_S_FLASH, TZ_NSC, TZ_S_RAM), so the linker scripts, the SAU and the
 * flash watermarks written by './fw provision-tz' always agree. */
#ifndef FW_TZ_H
#define FW_TZ_H

#include "fw.h"

/* SAU regions, SRAM block security (GTZC MPCBB), non-secure pins and IRQs,
 * FPU access for the non-secure world, SecureFault enable. */
void tz_init(void);

/* Point the non-secure VTOR/MSP at the non-secure image and branch to it.
 * Does not return. */
__attribute__((noreturn)) void tz_start_nonsecure(void);

/* Filled in by SecureFault_Handler, for inspection with the debugger. */
extern volatile uint32_t tz_fault_sfsr, tz_fault_sfar;

#endif
