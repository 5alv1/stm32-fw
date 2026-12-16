/* crc_v2.c - the CRC unit with bit reversal and byte input (F0, G0, L5, G5).
 * Its reset state (polynomial 0x04C11DB7, initial value all ones) is CRC-32's;
 * only the bit order has to be turned around. */
#include "crc.h"

/* CR.REV_IN: mirror the bits of each byte, or of each whole word, which also
 * puts a little-endian word's first byte first. */
#define REV_IN_BYTE (1u << CRC_CR_REV_IN_Pos)
#define REV_IN_WORD (3u << CRC_CR_REV_IN_Pos)
/* CR.REV_OUT = bit-reversed output. Bit 7 alone: on the G5 the field has two
 * bits, and 11 means no reversal (RM0514). */
#define REV_OUT_BITS (1u << CRC_CR_REV_OUT_Pos)

uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    CRC_CLK_ENABLE();
    CRC->CR = REV_OUT_BITS | REV_IN_BYTE | CRC_CR_RESET;
    /* A byte access to DR feeds 8 bits. */
    for (; len != 0u && ((uintptr_t)p & 3u) != 0u; len--) {
        *(volatile uint8_t *)&CRC->DR = *p++;
    }
    if (len >= 4u) {
        CRC->CR = REV_OUT_BITS | REV_IN_WORD;
        for (; len >= 4u; len -= 4u, p += 4) {
            CRC->DR = *(const uint32_t *)(const void *)p;
        }
        CRC->CR = REV_OUT_BITS | REV_IN_BYTE;
    }
    for (; len != 0u; len--) {
        *(volatile uint8_t *)&CRC->DR = *p++;
    }
    return ~CRC->DR;
}
