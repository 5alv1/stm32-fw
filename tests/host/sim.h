/* sim.h - the little that host driver tests share. Each test_*.c is a program
 * of its own: it links the real drivers of one board, with plain memory mapped
 * at the addresses of the peripherals. Memory has no side effects, so a test
 * sets the flags the hardware would set, directly or from sim_hw, and then
 * looks at what the driver wrote. */
#ifndef FW_SIM_H
#define FW_SIM_H

#include <stdio.h>
#include <stdlib.h>

#include "fw.h"

/* Runs on every millis() call, i.e. inside the drivers' waiting loops. */
extern void (*sim_hw)(void);

/* A register the hardware writes, even where the header makes it read-only. */
#define HW(reg) (*(volatile uint32_t *)(uintptr_t)&(reg))

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                     \
        }                                                                \
    } while (0)

#endif
