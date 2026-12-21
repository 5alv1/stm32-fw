/* fw_base.h - everything except the chip layer. Included by fw.h, and by
 * chip/<fam>/chip.h so an editor can open that header on its own.
 *
 * fw.h is the header to include; it is fw_base.h + chip.h.
 *
 * Include order is the configuration model:
 *   device header (CMSIS)  ->  registers, IRQ numbers, bit names
 *   config.h  (app/)       ->  what you want: clock speed, baud, priorities
 *   board.h   (boards/x/)  ->  what the PCB has: crystal, pins, which UART
 *   chip.h    (chip/fam/)  ->  derives dividers, clock enables, limits, and
 *                              rejects impossible combinations at compile time
 */
#ifndef FW_BASE_H
#define FW_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include FW_DEVICE_HEADER

#define FW_WORLD_ANY 0 /* no TrustZone: one image owns everything */
#define FW_WORLD_S   1 /* TrustZone secure image */
#define FW_WORLD_NS  2 /* TrustZone non-secure image */

#ifndef FW_WORLD
#define FW_WORLD FW_WORLD_ANY
#endif
#ifndef FW_TZ
#define FW_TZ 0
#endif

#define FW_CAT(a, b)  a##b
#define FW_XCAT(a, b) FW_CAT(a, b)
#define FW_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define FW_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)

/* For one optional trailing argument: FW_PICK2(__VA_ARGS__, two, one, )
 * expands to `one` when __VA_ARGS__ is one argument and `two` when it is two. */
#define FW_PICK2(a, b, name, ...) name

/* Clock source selectors used by config.h. */
#define CLK_SRC_HSI 1
#define CLK_SRC_HSE 2
#define CLK_SRC_MSI 3

/* Both TrustZone images must see the same list (tz_irq.h). One written in an
 * application source would pass the check and never be handed over. A build
 * that defines it for every file (-include) says so with the second macro. */
#if defined(CFG_TZ_NS_IRQS) && !defined(CFG_TZ_NS_IRQS_FROM_BUILD)
#error "define CFG_TZ_NS_IRQS in app/config.h: the secure image must see it too"
#endif
#if defined(CFG_TZ_S_PERIPHS) && !defined(CFG_TZ_S_PERIPHS_FROM_BUILD)
#error "define CFG_TZ_S_PERIPHS in app/config.h: the secure image must see it too"
#endif
#include "config.h"
#include "board.h"

#endif
