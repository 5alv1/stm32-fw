/* The AES driver (drivers/aes.c). Memory computes nothing, so this checks what
 * is written to the unit, in order (wlog.h): the key and IV as numbers, the
 * phases of GCM, the zero-padded last blocks, NPBLB, the length block, and the
 * reset at the end. What the unit makes of them is checked on a board
 * (tests/aes_kat.c). DOUTR reads the same word every time here, so the output
 * bytes are a pattern: 00 01 02 03 repeated. */
#include "aes.h"
#include "sim.h"
#include "wlog.h"

#if FW_AES_VERSION

static unsigned pos; /* next entry of the log to look at */

#define EXPECT(r_, v_)                                      \
    do {                                                    \
        CHECK(pos < wlog_n);                                \
        CHECK(wlog_buf[pos].addr == (uintptr_t)&(r_));      \
        CHECK(wlog_buf[pos].val == (uint32_t)(v_));         \
        pos++;                                              \
    } while (0)

#define DT AES_CR_DATATYPE_1
#define GCM (AES_CR_CHMOD_0 | AES_CR_CHMOD_1)
#define NPBLB(n) ((uint32_t)(n) << AES_CR_NPBLB_Pos)

static uint32_t be(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static void ready(void)
{
    HW(AES->ISR) = AES_ISR_CCF; /* every wait ends at once */
    HW(AES->SR) = 0u;
    HW(AES->DOUTR) = 0x03020100u;
}

/* The reset the driver ends every call with. */
static void expect_reset(void)
{
    EXPECT(AES->CR, AES_CR_IPRST);
    EXPECT(AES->CR, 0u);
    EXPECT(AES->ICR, AES_ICR_CCF | AES_ICR_RWEIF | AES_ICR_KEIF | AES_ICR_RNGEIF);
}

/* `n` DINR words of the bytes at `p`, zero-padded to a block. */
static void expect_block(const uint8_t *p, size_t n)
{
    for (unsigned w = 0; w < 4u; w++) {
        uint8_t word[4] = {0};
        for (unsigned b = 0; b < 4u; b++) {
            if (4u * w + b < n) {
                word[b] = p[4u * w + b];
            }
        }
        EXPECT(AES->DINR, le(word));
    }
}

static void expect_done(void)
{
    EXPECT(AES->ICR, AES_ICR_CCF);
}

static uint8_t key[32], iv[12], aad[40], plain[64], out[64], tag[16];

static void data(void)
{
    for (unsigned i = 0; i < sizeof key; i++) {
        key[i] = (uint8_t)(0x10u + 3u * i);
    }
    for (unsigned i = 0; i < sizeof iv; i++) {
        iv[i] = (uint8_t)(0xA0u + i);
    }
    for (unsigned i = 0; i < sizeof aad; i++) {
        aad[i] = (uint8_t)(0x40u + 7u * i);
    }
    for (unsigned i = 0; i < sizeof plain; i++) {
        plain[i] = (uint8_t)(0x20u + 5u * i);
    }
}

static void test_gcm(bool decrypt, size_t key_len, size_t aad_len, size_t len)
{
    data();
    ready();
    for (unsigned i = 0; i < sizeof out; i++) {
        out[i] = 0xEE;
    }
    uint8_t expected_tag[16];
    for (unsigned i = 0; i < 16u; i++) {
        expected_tag[i] = (uint8_t)(i & 3u); /* DOUTR's pattern */
        tag[i] = expected_tag[i];            /* decrypt compares with it */
    }
    struct aes_gcm g = {.key = key, .key_len = key_len, .iv = iv, .aad = aad_len ? aad : NULL,
                        .aad_len = aad_len, .tag = tag, .tag_len = 16u};
    wlog_clear();
    pos = 0;
    enum fw_status s = decrypt ? aes_gcm_decrypt(&g, plain, len, out) : aes_gcm_encrypt(&g, plain, len, out);
    CHECK(s == FW_OK);

    uint32_t c0 = DT | GCM | (decrypt ? AES_CR_MODE_1 : 0u) | (key_len == 32u ? AES_CR_KEYSIZE : 0u);
    expect_reset();
    EXPECT(AES->CR, c0);
    if (key_len == 16u) {
        EXPECT(AES->KEYR3, be(key));
        EXPECT(AES->KEYR2, be(key + 4));
        EXPECT(AES->KEYR1, be(key + 8));
        EXPECT(AES->KEYR0, be(key + 12));
    } else {
        EXPECT(AES->KEYR7, be(key));
        EXPECT(AES->KEYR6, be(key + 4));
        EXPECT(AES->KEYR5, be(key + 8));
        EXPECT(AES->KEYR4, be(key + 12));
        EXPECT(AES->KEYR3, be(key + 16));
        EXPECT(AES->KEYR2, be(key + 20));
        EXPECT(AES->KEYR1, be(key + 24));
        EXPECT(AES->KEYR0, be(key + 28));
    }
    /* Init phase: IV, then the counter 2, then on. */
    EXPECT(AES->CR, c0);
    EXPECT(AES->IVR3, be(iv));
    EXPECT(AES->IVR2, be(iv + 4));
    EXPECT(AES->IVR1, be(iv + 8));
    EXPECT(AES->IVR0, 2u);
    EXPECT(AES->CR, c0 | AES_CR_EN);
    expect_done();
    /* Header phase (also entered with no header, and left at once). */
    uint32_t hdr = c0 | AES_CR_EN | AES_CR_CPHASE_0;
    EXPECT(AES->CR, hdr);
    EXPECT(AES->CR, hdr);
    EXPECT(AES->CR, hdr);
    for (size_t done = 0; done < aad_len; done += 16u) {
        size_t n = aad_len - done < 16u ? aad_len - done : 16u;
        expect_block(aad + done, n);
        expect_done();
    }
    /* Payload phase; NPBLB (encryption only) before the last, partial block. */
    uint32_t pay = c0 | AES_CR_EN | AES_CR_CPHASE_1;
    EXPECT(AES->CR, pay);
    for (size_t done = 0; done < len; done += 16u) {
        size_t n = len - done < 16u ? len - done : 16u;
        if (n < 16u && !decrypt) {
            EXPECT(AES->CR, pay | NPBLB(16u - n));
        }
        expect_block(plain + done, n);
        expect_done();
    }
    /* Final phase: lengths in bits. */
    EXPECT(AES->CR, c0 | AES_CR_EN | AES_CR_CPHASE);
    EXPECT(AES->DINR, 0u);
    EXPECT(AES->DINR, 8u * aad_len);
    EXPECT(AES->DINR, 0u);
    EXPECT(AES->DINR, 8u * len);
    expect_done();
    expect_reset();
    CHECK(pos == wlog_n);

    /* The result: the pattern, cut to the length, and the tag. */
    for (unsigned i = 0; i < len; i++) {
        CHECK(out[i] == (i & 3u));
    }
    CHECK(out[len] == 0xEE); /* nothing past the end */
    if (!decrypt) {
        for (unsigned i = 0; i < 16u; i++) {
            CHECK(tag[i] == expected_tag[i]);
        }
    }
}

static void test_ctr(size_t key_len, size_t len, uint32_t low)
{
    data();
    ready();
    uint8_t counter[16];
    for (unsigned i = 0; i < 12u; i++) {
        counter[i] = (uint8_t)(0xF0u + i);
    }
    counter[12] = (uint8_t)(low >> 24);
    counter[13] = (uint8_t)(low >> 16);
    counter[14] = (uint8_t)(low >> 8);
    counter[15] = (uint8_t)low;
    for (unsigned i = 0; i < sizeof out; i++) {
        out[i] = 0xEE;
    }
    wlog_clear();
    pos = 0;
    CHECK(aes_ctr(key, key_len, counter, plain, len, out) == FW_OK);

    uint32_t c0 = DT | AES_CR_CHMOD_1 | (key_len == 32u ? AES_CR_KEYSIZE : 0u);
    expect_reset();
    EXPECT(AES->CR, c0);
    if (key_len == 16u) {
        EXPECT(AES->KEYR3, be(key));
        EXPECT(AES->KEYR2, be(key + 4));
        EXPECT(AES->KEYR1, be(key + 8));
        EXPECT(AES->KEYR0, be(key + 12));
    } else {
        EXPECT(AES->KEYR7, be(key));
        EXPECT(AES->KEYR6, be(key + 4));
        EXPECT(AES->KEYR5, be(key + 8));
        EXPECT(AES->KEYR4, be(key + 12));
        EXPECT(AES->KEYR3, be(key + 16));
        EXPECT(AES->KEYR2, be(key + 20));
        EXPECT(AES->KEYR1, be(key + 24));
        EXPECT(AES->KEYR0, be(key + 28));
    }
    EXPECT(AES->IVR3, be(counter));
    EXPECT(AES->IVR2, be(counter + 4));
    EXPECT(AES->IVR1, be(counter + 8));
    EXPECT(AES->IVR0, low);
    EXPECT(AES->CR, c0 | AES_CR_EN);
    for (size_t done = 0; done < len; done += 16u) {
        expect_block(plain + done, len - done < 16u ? len - done : 16u);
        expect_done();
    }
    expect_reset();
    CHECK(pos == wlog_n);
    for (unsigned i = 0; i < len; i++) {
        CHECK(out[i] == (i & 3u));
    }
    CHECK(out[len] == 0xEE);
}

#endif

int main(void)
{
#if FW_AES_VERSION
    wlog_watch(&AES->CR);
    aes_init();

    /* Lengths around the block, 128 and 256-bit keys, with and without header. */
    static const size_t lens[] = {0, 1, 15, 16, 17, 31, 32, 33, 48};
    static const size_t aads[] = {0, 1, 16, 17, 40};
    for (unsigned d = 0; d < 2u; d++) {
        for (unsigned k = 0; k < 2u; k++) {
            for (unsigned a = 0; a < sizeof aads / sizeof aads[0]; a++) {
                for (unsigned l = 0; l < sizeof lens / sizeof lens[0]; l++) {
                    test_gcm(d != 0u, k ? 32u : 16u, aads[a], lens[l]);
                }
            }
        }
    }
    test_ctr(16u, 0u, 5u);
    test_ctr(16u, 1u, 5u);
    test_ctr(16u, 48u, 0xFFFFFFD0u);
    test_ctr(32u, 32u, 0xFFFFFFFEu); /* FFFFFFFE and FFFFFFFF: the last that fits */

    /* Mistakes are refused before the unit is touched. */
    data();
    ready();
    struct aes_gcm g = {.key = key, .key_len = 24u, .iv = iv, .aad = aad, .aad_len = 4u,
                        .tag = tag, .tag_len = 16u};
    wlog_clear();
    CHECK(aes_gcm_encrypt(&g, plain, 16u, out) == FW_ERR_ARG);
    g.key_len = 16u;
    g.tag_len = 3u;
    CHECK(aes_gcm_encrypt(&g, plain, 16u, out) == FW_ERR_ARG);
    g.tag_len = 17u;
    CHECK(aes_gcm_decrypt(&g, plain, 16u, out) == FW_ERR_ARG);
    uint8_t counter[16] = {0};
    CHECK(aes_ctr(key, 20u, counter, plain, 16u, out) == FW_ERR_ARG);
    counter[12] = counter[13] = counter[14] = 0xFFu;
    counter[15] = 0xFEu;
    CHECK(aes_ctr(key, 16u, counter, plain, 33u, out) == FW_ERR_ARG); /* FE, FF, then a wrap */
    CHECK(wlog_n == 0u);
    CHECK(aes_ctr(key, 16u, counter, plain, 32u, out) == FW_OK);

    /* A tag that is wrong in any byte, or any bit, is refused and no plaintext
     * is given out; a tag cut to 12 bytes is compared on those 12 only. */
    for (unsigned i = 0; i < 16u; i++) {
        for (unsigned b = 0; b < 8u; b++) {
            for (unsigned j = 0; j < 16u; j++) {
                tag[j] = (uint8_t)(j & 3u);
            }
            tag[i] ^= (uint8_t)(1u << b);
            g.tag_len = 16u;
            for (unsigned j = 0; j < sizeof out; j++) {
                out[j] = 0xEE;
            }
            CHECK(aes_gcm_decrypt(&g, plain, 20u, out) == FW_ERR_AUTH);
            for (unsigned j = 0; j < 20u; j++) {
                CHECK(out[j] == 0u);
            }
            CHECK(out[20] == 0xEE);
            g.tag_len = 12u;
            CHECK(aes_gcm_decrypt(&g, plain, 20u, out) == (i < 12u ? FW_ERR_AUTH : FW_OK));
        }
    }
    for (unsigned j = 0; j < 16u; j++) {
        tag[j] = 0x77;
    }
    g.tag_len = 4u;
    CHECK(aes_gcm_encrypt(&g, plain, 20u, out) == FW_OK);
    CHECK(tag[0] == 0 && tag[1] == 1 && tag[2] == 2 && tag[3] == 3 && tag[4] == 0x77); /* only 4 bytes */

    /* In place. */
    g.tag_len = 16u;
    for (unsigned j = 0; j < 16u; j++) {
        tag[j] = (uint8_t)(j & 3u);
    }
    for (unsigned j = 0; j < sizeof out; j++) {
        out[j] = (uint8_t)(0x20u + j);
    }
    CHECK(aes_gcm_decrypt(&g, out, 33u, out) == FW_OK);
    for (unsigned j = 0; j < 33u; j++) {
        CHECK(out[j] == (j & 3u));
    }

    /* The unit never answers: a timeout, the tag zeroed, the unit reset. */
    HW(AES->ISR) = 0u;
    for (unsigned j = 0; j < 16u; j++) {
        tag[j] = 0x55;
    }
    wlog_clear();
    CHECK(aes_gcm_encrypt(&g, plain, 16u, out) == FW_ERR_TIMEOUT);
    CHECK(tag[0] == 0u && tag[15] == 0u);
    CHECK(wlog_n >= 3u);
    CHECK(wlog_buf[wlog_n - 3u].addr == (uintptr_t)&AES->CR && wlog_buf[wlog_n - 3u].val == AES_CR_IPRST);
    CHECK(wlog_buf[wlog_n - 2u].addr == (uintptr_t)&AES->CR && wlog_buf[wlog_n - 2u].val == 0u);
    for (unsigned j = 0; j < sizeof out; j++) {
        out[j] = 0xEE;
    }
    CHECK(aes_gcm_decrypt(&g, plain, 16u, out) == FW_ERR_TIMEOUT);
    CHECK(out[0] == 0u && out[15] == 0u); /* no plaintext on an error either */

    /* An access error flagged by the unit. */
    HW(AES->ISR) = AES_ISR_CCF | AES_ISR_RWEIF;
    CHECK(aes_ctr(key, 16u, counter, plain, 16u, out) == FW_ERR_BUS);
    HW(AES->ISR) = AES_ISR_CCF | AES_ISR_KEIF;
    CHECK(aes_gcm_encrypt(&g, plain, 16u, out) == FW_ERR_BUS);
    return 0;
#else
    return 0;
#endif
}
