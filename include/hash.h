/* hash.h - SHA-256 and HMAC-SHA256 on the chip's hash unit (L5, G5).
 *
 *   hash_init();                                   // after time_init()
 *   uint8_t digest[SHA256_SIZE];
 *   sha256(data, len, digest);
 *
 * or piece by piece, with sha256_start/update/finish. There is one unit, holding
 * one message: use it from one place at a time, and don't start anything else
 * (sha256, hmac_sha256) between sha256_start and sha256_finish. */
#ifndef FW_HASH_H
#define FW_HASH_H

#include <stddef.h>

#include "status.h"

/* chip.h sets this where there is a hash unit. */
#ifndef FW_HASH_VERSION
#define FW_HASH_VERSION 0
#endif

#define SHA256_SIZE 32u

#define hash_init()                                                          \
    do {                                                                     \
        FW_STATIC_ASSERT(FW_HASH_VERSION != 0, "this chip has no hash unit"); \
        hash_setup();                                                        \
    } while (0)

void hash_setup(void); /* what hash_init() calls */

void sha256_start(void);
void sha256_update(const void *data, size_t len);
/* FW_ERR_TIMEOUT only if the unit does not answer; `digest` is then zeroed. */
enum fw_status sha256_finish(uint8_t digest[SHA256_SIZE]);
enum fw_status sha256(const void *data, size_t len, uint8_t digest[SHA256_SIZE]);

/* HMAC (RFC 2104) with a key of any length. The unit is reset afterwards, so it
 * holds nothing derived from the key. */
enum fw_status hmac_sha256(const void *key, size_t key_len, const void *data, size_t len,
                           uint8_t mac[SHA256_SIZE]);

#endif
