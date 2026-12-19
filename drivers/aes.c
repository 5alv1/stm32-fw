/* aes.c - AES-GCM and AES-CTR on the AES unit of the G5 (see aes.h).
 *
 * The register sequence follows ST's HAL for this unit (stm32u5xx_hal_cryp.c:
 * CRYP_AESGCM_Process, CRYP_GCMCCM_SetHeaderPhase, HAL_CRYPEx_AESGCM_
 * GenerateAuthTAG), whose AES has the same registers as the G5's. */
#include "aes.h"

#include "fw.h"

#if FW_AES_VERSION /* empty elsewhere, so an editor can open it */

/* DATATYPE = 2 swaps the bytes of each word, so a block in memory (little-endian
 * words) reaches the unit in the order AES defines. The key and IV registers are
 * not swapped by it: they take the number, most significant byte first. */
#define CR_DATATYPE_BYTES AES_CR_DATATYPE_1
#define CR_MODE_ENCRYPT 0u /* CR.MODE = 00 */
#define CR_MODE_DECRYPT AES_CR_MODE_1
#define CR_CHMOD_CTR AES_CR_CHMOD_1                    /* CHMOD = 010 */
#define CR_CHMOD_GCM (AES_CR_CHMOD_0 | AES_CR_CHMOD_1) /* CHMOD = 011 */
#define CR_PHASE_INIT 0u /* CR.CPHASE (GCMPH in ST's HAL) */
#define CR_PHASE_HEADER AES_CR_CPHASE_0
#define CR_PHASE_PAYLOAD AES_CR_CPHASE_1
#define CR_PHASE_FINAL AES_CR_CPHASE
#define CR_MASK (AES_CR_DATATYPE | AES_CR_MODE | AES_CR_CHMOD | AES_CR_KEYSIZE)

#define ISR_ERRORS (AES_ISR_RWEIF | AES_ISR_KEIF)
#define ICR_ALL (AES_ICR_CCF | AES_ICR_RWEIF | AES_ICR_KEIF | AES_ICR_RNGEIF)

/* GCM's counter starts at 2: 1 is the block that encrypts the tag, which the
 * unit does itself (ST's HAL: "ICB, where 32-bit counter = 0x2"). */
#define GCM_FIRST_COUNTER 2u

void aes_setup(void)
{
    AES_CLK_ENABLE();
}

static uint32_t load_be(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void cr_set(uint32_t mask, uint32_t value)
{
    AES->CR = (AES->CR & ~mask) | value;
}

/* Back to the reset state: key and IV registers cleared, unit off. */
static void unit_reset(void)
{
    AES->CR = AES_CR_IPRST;
    AES->CR = 0u;
    AES->ICR = ICR_ALL;
}

/* Key, size and mode go in with the unit off. CHMOD, KEYSIZE, MODE and DATATYPE
 * can't change while it is on. */
static enum fw_status unit_begin(uint32_t chmod, uint32_t mode, const void *key, size_t key_len)
{
    if (key_len != 16u && key_len != 32u) {
        return FW_ERR_ARG;
    }
    unit_reset();
    AES->CR = CR_DATATYPE_BYTES | chmod | mode | (key_len == 32u ? AES_CR_KEYSIZE : 0u);
    const uint8_t *k = key;
    /* KEYR0 holds the last four bytes of the key; 128-bit keys use KEYR0..3. */
    volatile uint32_t *reg[8] = {&AES->KEYR7, &AES->KEYR6, &AES->KEYR5, &AES->KEYR4,
                                 &AES->KEYR3, &AES->KEYR2, &AES->KEYR1, &AES->KEYR0};
    for (size_t i = 0; i < key_len / 4u; i++) {
        *reg[(key_len == 32u ? 0u : 4u) + i] = load_be(k + 4u * i);
    }
    return FW_OK;
}

static void write_iv(const uint8_t block[AES_BLOCK_SIZE])
{
    AES->IVR3 = load_be(block);
    AES->IVR2 = load_be(block + 4);
    AES->IVR1 = load_be(block + 8);
    AES->IVR0 = load_be(block + 12);
}

/* The unit says it is done with what was written; then it is cleared. */
static enum fw_status wait_done(void)
{
    enum fw_status status = fw_wait_set(&AES->ISR, AES_ISR_CCF);
    if (status == FW_OK && (AES->ISR & ISR_ERRORS)) {
        status = FW_ERR_BUS;
    }
    AES->ICR = AES_ICR_CCF;
    return status;
}

static void put_block(const uint8_t block[AES_BLOCK_SIZE])
{
    for (unsigned i = 0; i < 4u; i++) {
        uint32_t word;
        __builtin_memcpy(&word, block + 4u * i, 4u);
        AES->DINR = word;
    }
}

static void get_block(uint8_t block[AES_BLOCK_SIZE])
{
    for (unsigned i = 0; i < 4u; i++) {
        uint32_t word = AES->DOUTR;
        __builtin_memcpy(block + 4u * i, &word, 4u);
    }
}

/* One block in, one block out. */
static enum fw_status crypt_block(const uint8_t in[AES_BLOCK_SIZE], uint8_t out[AES_BLOCK_SIZE])
{
    put_block(in);
    enum fw_status status = wait_done();
    if (status == FW_OK) {
        get_block(out);
    }
    return status;
}

/* `len` bytes through the unit, the last block padded with zeros. `in` is read
 * before `out` is written for the same block, so the two may be one buffer. */
static enum fw_status crypt(const uint8_t *in, uint8_t *out, size_t len, uint32_t npblb_encrypt)
{
    enum fw_status status = FW_OK;
    while (status == FW_OK && len >= AES_BLOCK_SIZE) {
        uint8_t block[AES_BLOCK_SIZE];
        __builtin_memcpy(block, in, AES_BLOCK_SIZE);
        status = crypt_block(block, block);
        __builtin_memcpy(out, block, AES_BLOCK_SIZE);
        in += AES_BLOCK_SIZE;
        out += AES_BLOCK_SIZE;
        len -= AES_BLOCK_SIZE;
    }
    if (status == FW_OK && len != 0u) {
        uint8_t block[AES_BLOCK_SIZE] = {0};
        __builtin_memcpy(block, in, len);
        if (npblb_encrypt) { /* GCM encryption: the unit must not hash the padding */
            cr_set(AES_CR_NPBLB, (AES_BLOCK_SIZE - len) << AES_CR_NPBLB_Pos);
        }
        status = crypt_block(block, block);
        __builtin_memcpy(out, block, len);
    }
    return status;
}

/* Header phase: the additional data, hashed and not encrypted. */
static enum fw_status gcm_header(const uint8_t *aad, size_t aad_len)
{
    cr_set(AES_CR_CPHASE, CR_PHASE_HEADER);
    cr_set(AES_CR_DATATYPE, CR_DATATYPE_BYTES); /* before the unit is switched on again (ST's HAL) */
    cr_set(AES_CR_EN, AES_CR_EN);
    enum fw_status status = FW_OK;
    while (status == FW_OK && aad_len != 0u) {
        uint8_t block[AES_BLOCK_SIZE] = {0};
        size_t n = aad_len < AES_BLOCK_SIZE ? aad_len : AES_BLOCK_SIZE;
        __builtin_memcpy(block, aad, n);
        put_block(block);
        status = wait_done(); /* the header phase has no output */
        aad += n;
        aad_len -= n;
    }
    return status;
}

static bool equal_const_time(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t diff = 0u;
    for (size_t i = 0; i < n; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0u;
}

static void wipe(void *p, size_t n)
{
    volatile uint8_t *q = p;
    while (n--) {
        *q++ = 0u;
    }
}

static enum fw_status gcm(const struct aes_gcm *g, bool decrypt, const void *in, size_t len,
                          void *out, uint8_t tag[AES_GCM_TAG_MAX])
{
    if (g->tag_len < 4u || g->tag_len > AES_GCM_TAG_MAX) {
        return FW_ERR_ARG;
    }
    enum fw_status status =
        unit_begin(CR_CHMOD_GCM, decrypt ? CR_MODE_DECRYPT : CR_MODE_ENCRYPT, g->key, g->key_len);
    if (status != FW_OK) {
        return status;
    }

    /* Init phase: the unit derives the hash key and takes in the IV. */
    uint8_t icb[AES_BLOCK_SIZE];
    __builtin_memcpy(icb, g->iv, AES_GCM_IV_SIZE);
    icb[12] = 0u;
    icb[13] = 0u;
    icb[14] = 0u;
    icb[15] = GCM_FIRST_COUNTER;
    cr_set(AES_CR_CPHASE, CR_PHASE_INIT);
    write_iv(icb);
    cr_set(AES_CR_EN, AES_CR_EN);
    status = wait_done();

    if (status == FW_OK) {
        status = gcm_header(g->aad, g->aad_len);
    }
    if (status == FW_OK) { /* payload phase */
        cr_set(AES_CR_CPHASE | AES_CR_NPBLB, CR_PHASE_PAYLOAD);
        status = crypt(in, out, len, !decrypt);
    }
    if (status == FW_OK) { /* final phase: the lengths in bits, 64 bits each, give the tag */
        status = fw_wait_clear(&AES->SR, AES_SR_BUSY);
    }
    if (status == FW_OK) {
        cr_set(AES_CR_CPHASE | AES_CR_NPBLB, CR_PHASE_FINAL);
        uint64_t aad_bits = (uint64_t)g->aad_len * 8u, data_bits = (uint64_t)len * 8u;
        AES->DINR = (uint32_t)(aad_bits >> 32);
        AES->DINR = (uint32_t)aad_bits;
        AES->DINR = (uint32_t)(data_bits >> 32);
        AES->DINR = (uint32_t)data_bits;
        status = wait_done();
        if (status == FW_OK) {
            get_block(tag);
        }
    }
    unit_reset();
    return status;
}

enum fw_status aes_gcm_encrypt(const struct aes_gcm *g, const void *in, size_t len, void *out)
{
    uint8_t full[AES_GCM_TAG_MAX] = {0};
    enum fw_status status = gcm(g, false, in, len, out, full);
    if (status == FW_OK) {
        __builtin_memcpy(g->tag, full, g->tag_len);
    } else { /* `out` is left as it is: with out == in it may be the caller's only copy */
        wipe(g->tag, g->tag_len < AES_GCM_TAG_MAX ? g->tag_len : AES_GCM_TAG_MAX);
    }
    return status;
}

enum fw_status aes_gcm_decrypt(const struct aes_gcm *g, const void *in, size_t len, void *out)
{
    uint8_t full[AES_GCM_TAG_MAX] = {0};
    enum fw_status status = gcm(g, true, in, len, out, full);
    if (status == FW_OK && !equal_const_time(full, g->tag, g->tag_len)) {
        status = FW_ERR_AUTH;
    }
    if (status != FW_OK && status != FW_ERR_ARG) {
        wipe(out, len);
    }
    return status;
}

enum fw_status aes_ctr(const void *key, size_t key_len, const uint8_t counter[AES_BLOCK_SIZE],
                       const void *in, size_t len, void *out)
{
    /* The blocks used are counter .. counter + blocks - 1 in the last 32 bits. */
    uint32_t blocks = (uint32_t)((len + AES_BLOCK_SIZE - 1u) / AES_BLOCK_SIZE);
    uint32_t low = load_be(counter + 12);
    if (blocks != 0u && low + (blocks - 1u) < low) {
        return FW_ERR_ARG;
    }
    enum fw_status status = unit_begin(CR_CHMOD_CTR, CR_MODE_ENCRYPT, key, key_len);
    if (status != FW_OK) {
        return status;
    }
    write_iv(counter);
    cr_set(AES_CR_EN, AES_CR_EN);
    status = crypt(in, out, len, false);
    unit_reset();
    return status;
}

#endif
