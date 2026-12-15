/* The MPCBB split arithmetic of the chips' tz.c (include/tz_sram.h) for every
 * TZ_S_RAM a G5 (512-byte blocks, SRAM1..3 of 32/64/16 KB) or an L5 (256-byte
 * blocks, SRAM1 192 KB, SRAM2 64 KB) accepts, including splits inside an SRAM. */
#include <stdio.h>

#include "tz_sram.h"

static unsigned failures;

#define CHECK(cond)                                              \
    do {                                                         \
        if (!(cond)) {                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                          \
        }                                                        \
    } while (0)

struct sram {
    uint32_t first, size;
};

/* Every register of every SRAM against the definition: a block is secure when
 * its address is below s_ram; nothing is set past the end of an SRAM. */
static void sweep(const struct sram *s, unsigned n, uint32_t block, uint32_t total)
{
    for (uint32_t s_ram = 0; s_ram <= total; s_ram += block) {
        for (unsigned i = 0; i < n; i++) {
            uint32_t blocks = s[i].size / block, regs = TZ_MPCBB_REGS(s[i].size, block);
            CHECK(regs == (blocks + 31u) / 32u);
            uint32_t secure = 0;
            for (uint32_t r = 0; r < regs; r++) {
                uint32_t w = tz_mpcbb_word(s[i].first, s[i].size, block, s_ram, r);
                for (uint32_t bit = 0; bit < 32u; bit++) {
                    uint32_t b = r * 32u + bit;
                    int want = b < blocks && s[i].first + b * block < s_ram;
                    CHECK(((w >> bit) & 1u) == (uint32_t)want);
                    secure += (w >> bit) & 1u;
                }
            }
            /* Secure blocks of this SRAM = the part of [0, s_ram) inside it. */
            uint32_t lo = s_ram > s[i].first ? s_ram - s[i].first : 0u;
            if (lo > s[i].size) {
                lo = s[i].size;
            }
            CHECK(secure * block == lo);
        }
    }
}

int main(void)
{
    static const struct sram g5[] = {{0, 0x8000}, {0x8000, 0x10000}, {0x18000, 0x4000}};
    static const struct sram l5[] = {{0, 0x30000}, {0x30000, 0x10000}};

    CHECK(TZ_MPCBB_REGS(0x8000u, 512u) == 2u);
    CHECK(TZ_MPCBB_REGS(0x10000u, 512u) == 4u);
    CHECK(TZ_MPCBB_REGS(0x4000u, 512u) == 1u);
    CHECK(TZ_MPCBB_REGS(0x30000u, 256u) == 24u);
    CHECK(TZ_MPCBB_REGS(0x10000u, 256u) == 8u);

    sweep(g5, 3, 512u, 0x1C000u);
    sweep(l5, 2, 256u, 0x40000u);

    /* A split inside SRAM2 (G5): 0xA000 = 8 KB into it = 16 blocks. */
    CHECK(tz_mpcbb_word(0x8000, 0x10000, 512u, 0xA000u, 0) == 0x0000FFFFu);
    CHECK(tz_mpcbb_word(0x8000, 0x10000, 512u, 0xA000u, 1) == 0u);
    CHECK(tz_mpcbb_word(0, 0x8000, 512u, 0xA000u, 1) == 0xFFFFFFFFu);

    printf(failures ? "tz_sram: %u failures\n" : "tz_sram: ok\n", failures);
    return failures != 0;
}
