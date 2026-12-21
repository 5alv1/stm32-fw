/* tz_periph.h - peripherals only the TrustZone secure image may use.
 *
 * Peripherals reset to non-secure (TZSC): the non-secure image can use them,
 * and their pins and interrupts are only half of what keeps it away. List the
 * ones that are secure's own, by their driver stem, in board.h
 * (BOARD_TZ_S_PERIPHS) or config.h (CFG_TZ_S_PERIPHS):
 *
 *   #define CFG_TZ_S_PERIPHS(X) X(UART_USART2) X(PERIPH_RNG)
 *
 * The secure image sets their TZSC bits (chip.h: <stem>_TZSEC). The non-secure
 * image stops at build time when it initialises a listed peripheral
 * (FW_CHECK_NS_PERIPH, in the drivers that take a stem). Not covered by the
 * list, and still yours to make secure: its pins (BOARD_PINS, column `S`), its
 * interrupt (leave it out of the NS list), and the DMA channel it uses.
 *
 * Stems: those of the drivers (UART_*, SPI_*, I2C_*, TIM_*, ADC_*, DAC_*) and,
 * for units that have no stem, PERIPH_RNG, PERIPH_HASH, PERIPH_CRC, PERIPH_IWDG,
 * PERIPH_USB and, where the chip has it, PERIPH_AES. Their functions (rng_read,
 * hash_*) are not checked at build time: the non-secure access just fails. */
#ifndef FW_TZ_PERIPH_H
#define FW_TZ_PERIPH_H

#include <stdint.h>

#include "fw_base.h"

#ifndef BOARD_TZ_S_PERIPHS
#define BOARD_TZ_S_PERIPHS(X)
#endif
#ifndef CFG_TZ_S_PERIPHS
#define CFG_TZ_S_PERIPHS(X)
#endif
#define FW_TZ_S_PERIPHS(X) BOARD_TZ_S_PERIPHS(X) CFG_TZ_S_PERIPHS(X)

#define FW_TZ_PERIPH_MSG                                                         \
    "TrustZone: this peripheral is secure (BOARD_TZ_S_PERIPHS, CFG_TZ_S_PERIPHS): " \
    "the non-secure image cannot use it"

/* Is `inst`'s register block the one of a listed stem? Compared by address, in
 * a constant expression. The enumerator carries `inst` into the list's macro. */
#define FW_TZ_PERIPH_EQ_(stem) || ((uintptr_t)FW_XCAT(stem, _REG) == (uintptr_t)fw_tz_subject_)

#if FW_WORLD == FW_WORLD_NS
#define FW_CHECK_NS_PERIPH(inst)                                                 \
    ((void)({                                                                    \
        enum { fw_tz_subject_ = (uintptr_t)FW_XCAT(inst, _REG) };                \
        FW_STATIC_ASSERT(!(0 FW_TZ_S_PERIPHS(FW_TZ_PERIPH_EQ_)), FW_TZ_PERIPH_MSG); \
        0;                                                                       \
    }))
#else
#define FW_CHECK_NS_PERIPH(inst) ((void)0)
#endif

#endif
