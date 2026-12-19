/* aes.h - AES-GCM and AES-CTR on the chip's AES unit (G5).
 *
 *   aes_init();                                    // once, after time_init()
 *
 *   struct aes_gcm g = {.key = key, .key_len = 16u, .iv = iv,   // 12 bytes
 *                       .aad = hdr, .aad_len = hdr_len,         // may be 0
 *                       .tag = tag, .tag_len = 16u};
 *   aes_gcm_encrypt(&g, plain, len, cipher);       // fills `tag`
 *   aes_gcm_decrypt(&g, cipher, len, plain);       // FW_ERR_AUTH if `tag` is wrong
 *
 * Each call is one whole message: key, IV, header, data. The unit holds one
 * message at a time, so use it from one place at a time. Keys are 128 or 256 bits
 * (the unit has no 192-bit mode). `out` may be the same buffer as `in`, but
 * must not overlap it any other way. The key stays wherever the application
 * keeps it; every call resets the unit afterwards, so its key and IV registers
 * hold nothing.
 *
 * Never use one (key, IV) pair twice for GCM: with a repeated IV the plaintext
 * and the authentication key can be recovered. */
#ifndef FW_AES_H
#define FW_AES_H

#include <stddef.h>

#include "status.h"

/* chip.h sets this where there is an AES unit. */
#ifndef FW_AES_VERSION
#define FW_AES_VERSION 0
#endif

#define AES_BLOCK_SIZE 16u
#define AES_GCM_IV_SIZE 12u  /* the only IV length supported */
#define AES_GCM_TAG_MAX 16u

#define aes_init()                                                          \
    do {                                                                    \
        FW_STATIC_ASSERT(FW_AES_VERSION != 0, "this chip has no AES unit"); \
        aes_setup();                                                        \
    } while (0)

void aes_setup(void); /* what aes_init() calls */

struct aes_gcm {
    const void *key;     /* 16 or 32 bytes */
    size_t key_len;
    const uint8_t *iv;   /* AES_GCM_IV_SIZE bytes, never reused with this key */
    const void *aad;     /* authenticated but not encrypted; NULL when aad_len is 0 */
    size_t aad_len;
    uint8_t *tag;        /* encrypt writes it, decrypt reads it */
    size_t tag_len;      /* 4 to AES_GCM_TAG_MAX bytes; 12 or 16 are the usual */
};

/* FW_OK; FW_ERR_ARG (key_len, tag_len); FW_ERR_TIMEOUT or FW_ERR_BUS if the unit
 * does not answer or reports an access error. On an error the tag is zeroed
 * and `out` is unspecified: with out == in the input may be gone too, so keep
 * a copy if a retry matters. */
enum fw_status aes_gcm_encrypt(const struct aes_gcm *g, const void *in, size_t len, void *out);

/* As above, and FW_ERR_AUTH when the tag does not match: `out` is zeroed then,
 * so unauthenticated plaintext never reaches the caller (with out == in, that
 * is the ciphertext too). The tag is compared in constant time. */
enum fw_status aes_gcm_decrypt(const struct aes_gcm *g, const void *in, size_t len, void *out);

/* CTR: out = in XOR keystream, the same call decrypts. `counter` is the first
 * 16-byte counter block, big-endian, increased by one per block. Its last
 * 32 bits must not wrap during the call (FW_ERR_ARG): the unit's behaviour
 * past that is not relied on. CTR does not authenticate: use GCM unless a
 * protocol asks for CTR. */
enum fw_status aes_ctr(const void *key, size_t key_len, const uint8_t counter[AES_BLOCK_SIZE],
                       const void *in, size_t len, void *out);

#endif
