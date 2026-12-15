/* tz_sram.h - MPCBB register words for a secure/non-secure split of SRAM.
 * Pure arithmetic, so tests/host/test_tz_sram.c can check it for every split. */
#ifndef FW_TZ_SRAM_H
#define FW_TZ_SRAM_H

#include <stdint.h>

/* MPCBB blocks of one SRAM per register (one bit per block). */
#define TZ_MPCBB_BLOCKS_PER_REG 32u

/* The word of MPCBB register `reg` for an SRAM of `size` bytes that starts
 * `first` bytes after the start of the first SRAM. Blocks of `block` bytes
 * that start below `s_ram` are secure (bit set); bits for blocks past the end
 * of the SRAM stay 0. */
static inline uint32_t tz_mpcbb_word(uint32_t first, uint32_t size, uint32_t block, uint32_t s_ram,
                                     uint32_t reg)
{
    uint32_t word = 0;
    for (uint32_t bit = 0; bit < TZ_MPCBB_BLOCKS_PER_REG; bit++) {
        uint32_t b = reg * TZ_MPCBB_BLOCKS_PER_REG + bit;
        if (b < size / block && first + b * block < s_ram) {
            word |= 1u << bit;
        }
    }
    return word;
}

/* Registers an SRAM of `size` bytes has (the others do not exist). */
#define TZ_MPCBB_REGS(size, block) \
    (((size) / (block) + TZ_MPCBB_BLOCKS_PER_REG - 1u) / TZ_MPCBB_BLOCKS_PER_REG)

#endif
