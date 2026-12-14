/* hash.c - SHA-256 on the hash unit of the L5 and G5 (see hash.h). */
#include "hash.h"

#include "fw.h"

#if FW_HASH_VERSION /* empty elsewhere, so an editor can open it */

#define BLOCK 64u /* bytes; a longer HMAC key is hashed by the unit first */

/* CR.ALGO = SHA-256, and DATATYPE = bytes, so memory can be written as it is. */
#define CR_SHA256 (HASH_CR_ALGO_0 | HASH_CR_ALGO_1 | HASH_CR_DATATYPE_1)

/* The unit takes words; up to three bytes wait here for the rest of theirs. */
static uint32_t tail;
static uint32_t tail_len;

void hash_setup(void)
{
    HASH_CLK_ENABLE();
}

static void start(uint32_t mode)
{
    HASH->CR = CR_SHA256 | mode | HASH_CR_INIT;
    tail = 0;
    tail_len = 0;
}

/* The bus holds a write back while the unit is busy, so nothing to poll. */
static void feed(const void *data, size_t len)
{
    const uint8_t *p = data;
    for (; len && tail_len; len--) {
        tail |= (uint32_t)*p++ << (8u * tail_len);
        if (++tail_len == 4u) {
            HASH->DIN = tail;
            tail = 0;
            tail_len = 0;
        }
    }
    for (; len >= 4u; p += 4, len -= 4u) {
        uint32_t word;
        __builtin_memcpy(&word, p, 4u);
        HASH->DIN = word;
    }
    for (; len; len--) {
        tail |= (uint32_t)*p++ << (8u * tail_len++);
    }
}

/* Ends a message (or an HMAC part): the last word, how many of its bits count,
 * and go. */
static void end_part(void)
{
    if (tail_len) {
        HASH->DIN = tail;
    }
    uint32_t bits = 8u * tail_len; /* 0: the whole last word */
    HASH->STR = bits;
    HASH->STR = bits | HASH_STR_DCAL;
    tail = 0;
    tail_len = 0;
}

static enum fw_status read_digest(uint8_t *out)
{
    enum fw_status status = fw_wait_set(&HASH->SR, HASH_SR_DCIS);
    for (uint32_t i = 0; i < SHA256_SIZE / 4u; i++) {
        uint32_t word = status == FW_OK ? CHIP_HASH_DIGEST(i) : 0u;
        out[4u * i] = (uint8_t)(word >> 24);
        out[4u * i + 1u] = (uint8_t)(word >> 16);
        out[4u * i + 2u] = (uint8_t)(word >> 8);
        out[4u * i + 3u] = (uint8_t)word;
    }
    return status;
}

void sha256_start(void)
{
    start(0u);
}

void sha256_update(const void *data, size_t len)
{
    feed(data, len);
}

enum fw_status sha256_finish(uint8_t digest[SHA256_SIZE])
{
    end_part();
    return read_digest(digest);
}

enum fw_status sha256(const void *data, size_t len, uint8_t digest[SHA256_SIZE])
{
    sha256_start();
    feed(data, len);
    return sha256_finish(digest);
}

enum fw_status hmac_sha256(const void *key, size_t key_len, const void *data, size_t len,
                           uint8_t mac[SHA256_SIZE])
{
    /* The unit never finishes with an empty key (L552). HMAC pads the key with
     * zeros, so one zero byte is the same key. */
    static const uint8_t zero;
    if (key_len == 0u) {
        key = &zero;
        key_len = 1u;
    }
    /* The unit wants the key, the message, then the key again. */
    start(HASH_CR_MODE | (key_len > BLOCK ? HASH_CR_LKEY : 0u));
    feed(key, key_len);
    end_part();
    enum fw_status status = fw_wait_clear(&HASH->SR, HASH_SR_BUSY);
    if (status == FW_OK) {
        feed(data, len);
        end_part();
        status = fw_wait_clear(&HASH->SR, HASH_SR_BUSY);
    }
    if (status == FW_OK) {
        feed(key, key_len);
        end_part();
        status = read_digest(mac);
    }
    if (status != FW_OK) {
        for (uint32_t i = 0; i < SHA256_SIZE; i++) {
            mac[i] = 0u;
        }
    }
    start(0u); /* forget the key */
    return status;
}

#endif
