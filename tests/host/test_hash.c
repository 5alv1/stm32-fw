/* The hash unit driver (drivers/hash.c). The memory here computes nothing: this
 * checks what is written to the unit; the digests are checked on a board. */
#include "hash.h"
#include "sim.h"

#if FW_HASH_VERSION
/* What had been written each time the driver waited for the unit. */
static struct {
    uint32_t cr, din, str;
} part[8];
static uint32_t parts;

static void unit(void)
{
    if ((HASH->STR & HASH_STR_DCAL) && parts < 8u) {
        part[parts].cr = HASH->CR;
        part[parts].din = HASH->DIN;
        part[parts].str = HASH->STR & HASH_STR_NBLW;
        parts++;
        HW(HASH->STR) = 0u;
    }
    HW(HASH->SR) = HASH_SR_DCIS; /* not busy, digest ready */
}
#endif

int main(void)
{
#if FW_HASH_VERSION
    uint8_t out[SHA256_SIZE];
    static const uint8_t text[] = "abcdefghij";
    sim_hw = unit;
    hash_init();
    for (uint32_t i = 0; i < SHA256_SIZE / 4u; i++) {
        HW(CHIP_HASH_DIGEST(i)) = 0x00010203u + i * 0x04040404u;
    }

    HW(HASH->SR) = HASH_SR_DCIS;
    parts = 0;
    CHECK(sha256(text, 10u, out) == FW_OK);
    CHECK(parts == 1u && part[0].str == 16u); /* started, 16 bits in the last word */
    CHECK((HASH->CR & (HASH_CR_ALGO | HASH_CR_DATATYPE | HASH_CR_MODE)) ==
          (HASH_CR_ALGO_0 | HASH_CR_ALGO_1 | HASH_CR_DATATYPE_1));
    CHECK(HASH->DIN == ('i' | (uint32_t)'j' << 8));
    for (uint32_t i = 0; i < SHA256_SIZE; i++) {
        CHECK(out[i] == i); /* big-endian words */
    }

    /* Pieces that do not end on word boundaries join up. */
    sha256_start();
    sha256_update(text, 1u);
    sha256_update(text + 1, 2u);
    sha256_update(text + 3, 3u);
    CHECK(HASH->DIN == ('a' | (uint32_t)'b' << 8 | (uint32_t)'c' << 16 | (uint32_t)'d' << 24));
    sha256_update(text + 6, 2u);
    CHECK(HASH->DIN == ('e' | (uint32_t)'f' << 8 | (uint32_t)'g' << 16 | (uint32_t)'h' << 24));
    sha256_update(text + 8, 1u);
    parts = 0;
    CHECK(sha256_finish(out) == FW_OK);
    CHECK(part[0].din == 'i' && part[0].str == 8u);

    /* HMAC: key, message, key; then the unit is wiped. */
    HW(HASH->STR) = 0u;
    HW(HASH->SR) = HASH_SR_BUSY;
    parts = 0;
    CHECK(hmac_sha256("key", 3u, text, 6u, out) == FW_OK);
    CHECK(parts == 3u);
    CHECK(part[0].din == ('k' | (uint32_t)'e' << 8 | (uint32_t)'y' << 16) && part[0].str == 24u);
    CHECK(part[0].cr & HASH_CR_MODE);
    CHECK(!(part[0].cr & HASH_CR_LKEY));
    CHECK(part[1].din == ('e' | (uint32_t)'f' << 8) && part[1].str == 16u);
    CHECK(parts == 3u && part[2].din == part[0].din && part[2].str == 24u);
    CHECK(!(HASH->CR & HASH_CR_MODE));

    /* An empty key is sent as one zero byte: the unit hangs on none. */
    HW(HASH->SR) = HASH_SR_BUSY;
    HW(HASH->STR) = 0u;
    parts = 0;
    CHECK(hmac_sha256(NULL, 0u, text, 1u, out) == FW_OK);
    CHECK(part[0].din == 0u && part[0].str == 8u);

    /* A key longer than a block is announced as such. */
    static const uint8_t long_key[65];
    HW(HASH->SR) = HASH_SR_BUSY;
    HW(HASH->STR) = 0u;
    parts = 0;
    CHECK(hmac_sha256(long_key, sizeof long_key, text, 1u, out) == FW_OK);
    CHECK(part[0].cr & HASH_CR_LKEY);

    /* A unit that never finishes: no digest. */
    sim_hw = 0;
    HW(HASH->SR) = 0u;
    out[0] = 0xAAu;
    CHECK(sha256(text, 1u, out) == FW_ERR_TIMEOUT);
    CHECK(out[0] == 0u);
#endif
    return 0;
}
