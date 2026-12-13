/* fw.h - the one header everything includes.
 *
 * Include order is the configuration model:
 *   device header (CMSIS)  ->  registers, IRQ numbers, bit names
 *   config.h  (app/)       ->  what you want: clock speed, baud, priorities
 *   board.h   (boards/x/)  ->  what the PCB has: crystal, pins, which UART
 *   chip.h    (chip/fam/)  ->  derives dividers, clock enables, limits, and
 *                              rejects impossible combinations at compile time
 */
#ifndef FW_H
#define FW_H

#include "fw_base.h"
#include "chip.h"
#include "tz_irq.h"

/* Optional board hook, runs before clocks are touched (e.g. enable a supply). */
void board_early_init(void);

#endif
