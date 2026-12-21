/* tz.h - TrustZone partitioning, run by the secure image before it starts
 * the non-secure one. Every address comes from board.mk through the Makefile
 * (TZ_S_FLASH, TZ_NSC, TZ_S_RAM), so the linker scripts, the SAU and the
 * flash watermarks written by './fw provision-tz' always agree. */
#ifndef FW_TZ_H
#define FW_TZ_H

#include "fw.h"

/* Per family (chip/<family>/tz.c): tz_cpu_init(), then SRAM block security
 * (GTZC MPCBB), non-secure pins and IRQs. */
void tz_init(void);

/* Generic Cortex-M33 part (core/tz_m33.c): SAU regions, FPU access for the
 * non-secure world, SecureFault enable. */
void tz_cpu_init(void);

/* Hand the pins marked NS in BOARD_PINS and the BOARD_TZ_NS_IRQS interrupts
 * to the non-secure world, and make the peripherals of BOARD_TZ_S_PERIPHS /
 * CFG_TZ_S_PERIPHS (tz_periph.h) secure; the others reset to non-secure (TZSC). */
void tz_release_board(void);

/* Point the non-secure VTOR/MSP at the non-secure image and branch to it.
 * Does not return. */
__attribute__((noreturn)) void tz_start_nonsecure(void);

/* Filled in by SecureFault_Handler, for inspection with the debugger. */
extern volatile uint32_t tz_fault_sfsr, tz_fault_sfar;

#endif
