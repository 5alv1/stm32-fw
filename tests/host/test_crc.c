/* CRC-32 (drivers/crc_v1.c, crc_v2.c). Memory computes nothing, so this checks
 * what reaches the registers; the values are compared on the chip. */
#include "crc.h"
#include "sim.h"

#if FW_CRC_VERSION == 1
/* Bit by bit, the textbook way. */
static uint32_t reference(const uint8_t *p, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; bit++) {
            crc = crc >> 1 ^ (crc & 1u ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}
#endif

int main(void)
{
#if FW_CRC_VERSION == 1
    static const uint8_t text[] = "123456789";
    /* Under four bytes everything is software, on top of the unit's all ones. */
    for (size_t n = 0; n < 4u; n++) {
        HW(CRC->DR) = 0xFFFFFFFFu;
        CHECK(crc32(text, n) == reference(text, n));
    }
    crc32(text, 4u);
    CHECK(CRC->DR == __RBIT(0x34333231u)); /* "1234", mirrored */
#else
    /* Unaligned start: a byte, two words, no tail. */
    static _Alignas(4) uint8_t buf[16] = "xxx123456789";
    CHECK(crc32(buf + 3, 9u) == ~CRC->DR);
    CHECK(CRC->DR == 0x39383736u); /* the last word, "6789" */
    /* REV_OUT is bit 7 alone (bit 8 too would be "no reversal" on the G5),
     * REV_IN = 01 in bits 6:5. */
    CHECK(CRC->CR == 0xA0u);
    crc32(buf + 4, 3u);
    CHECK((CRC->DR & 0xFFu) == '4'); /* the last byte written alone */
#endif
    return 0;
}
