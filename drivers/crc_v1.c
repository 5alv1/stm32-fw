/* crc_v1.c - the fixed CRC unit (F4): words only, most significant bit first.
 * CRC-32 runs least significant bit first, so the bits are mirrored on the way
 * in and out; the last bytes that don't fill a word are done in software. */
#include "crc.h"

#define REFLECTED_POLY 0xEDB88320u

uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    CRC_CLK_ENABLE();
    CRC->CR = CRC_CR_RESET;
    for (; len >= 4u; len -= 4u, p += 4) {
        uint32_t word;
        __builtin_memcpy(&word, p, 4u); /* `data` need not be aligned */
        CRC->DR = __RBIT(word);
    }
    /* Untouched, the unit holds all ones, which mirrors to itself. */
    uint32_t crc = __RBIT(CRC->DR);
    for (; len != 0u; len--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; bit++) {
            crc = crc >> 1 ^ (crc & 1u ? REFLECTED_POLY : 0u);
        }
    }
    return ~crc;
}
