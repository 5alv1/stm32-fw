# AES-GCM and AES-CTR (AES unit)

`aes.h` uses the AES unit of the G564. On other chips `aes_init()` is a build
error. (The SAES unit, for secure keys, and PKA are not used yet.)

| Function | Does |
|---|---|
| `aes_init()` | Turns the unit on |
| `enum fw_status aes_gcm_encrypt(&g, in, len, out)` | Encrypts and writes the tag into `g.tag` |
| `enum fw_status aes_gcm_decrypt(&g, in, len, out)` | Checks `g.tag`, then decrypts; `FW_ERR_AUTH` if it does not match |
| `enum fw_status aes_ctr(key, key_len, counter, in, len, out)` | CTR: the same call encrypts and decrypts, and does not authenticate |

```c
uint8_t key[16], iv[AES_GCM_IV_SIZE], tag[16];   /* key: yours; iv: new for every message */
struct aes_gcm g = {.key = key, .key_len = sizeof key,
                    .iv = iv,
                    .aad = header, .aad_len = header_len,   /* sent in the clear, but authenticated */
                    .tag = tag, .tag_len = sizeof tag};

aes_init();
aes_gcm_encrypt(&g, plain, len, cipher);         /* send iv, header, cipher, tag */

if (aes_gcm_decrypt(&g, cipher, len, plain) == FW_ERR_AUTH) {
    /* forged or damaged: `plain` is all zeros */
}
```

Each call is one whole message and uses the unit alone; it is not reentrant, so
don't call it from an interrupt that can run while the main program is in the
middle of one. There is no streaming API yet. Keys are 128 or 256 bits (the unit
has no 192-bit mode), the IV is 96 bits (`AES_GCM_IV_SIZE`), and a tag is 4 to 16
bytes (12 or 16 are what protocols use). `out` may be `in`.

**Never use one (key, IV) pair twice** in GCM: two messages with the same pair give
away the XOR of their plaintexts, and the authentication key too. A counter that
only goes up, kept in flash (`flash.h`), or a random IV from `rng.h` with a key that
is changed long before 2^32 messages, are the usual ways.

When the tag is wrong the driver clears `out` (the whole length) and gives back
`FW_ERR_AUTH`, so no unauthenticated plaintext gets out. With `out == in` that
also destroys the ciphertext. The tag is compared in constant time. On any
error, `aes_gcm_encrypt` clears the tag and leaves `out` as it is, which with
`out == in` may mean the input is gone: keep a copy if you need to retry. After
every call the unit is reset, so its key and IV registers hold nothing; the key
stays wherever your program keeps it.

CTR: `counter` is the first 16-byte counter block, most significant byte first,
and each block adds one. The last 32 bits must not wrap during the call (that is
`FW_ERR_ARG`): that is what GCM does, and how the unit behaves past it is not
relied on. CTR gives no protection against changes; use GCM unless a protocol
asks for CTR.

| Status | When |
|---|---|
| `FW_ERR_ARG` | A key length other than 16 or 32, a tag length outside 4 to 16, or a counter that would wrap. Nothing was written to the unit |
| `FW_ERR_AUTH` | Decryption only: the tag does not match |
| `FW_ERR_TIMEOUT` | The unit did not finish a block in `CFG_IO_TIMEOUT_MS` |
| `FW_ERR_BUS` | The unit flagged a read/write order or key error |

**Not yet run on a board.** The register sequence follows ST's HAL for this unit
(`stm32u5xx_hal_cryp.c`, same registers as the G5's AES: ST has no G5 HAL), and
`tests/host/test_aes.c` checks every write the driver makes, in order, for GCM with
both key sizes and data and header lengths around the 16-byte block, and for CTR.
That cannot say what the unit makes of them: run `tests/aes_kat.c` on a G564RE
(`make BOARD=nucleo_g564re APP_SRCS=tests/aes_kat.c`, then `./fw monitor`): NIST's
GCM cases 1 and 2 and answers from OpenSSL for the lengths around the block, short
tags, in-place calls, and the refusals (wrong tag, changed data, header or IV, bad
lengths, a counter wrap). It prints `AES_KAT PASS`. Not done: DMA or interrupts
(it waits for each block), GCM with an IV other than 96 bits, CCM, ECB and CBC,
and the SAES unit.

## Useful macros

| Macro | Gives |
|---|---|
| `AES_BLOCK_SIZE` | 16, the block and counter size |
| `AES_GCM_IV_SIZE` | 12, the only IV length |
| `AES_GCM_TAG_MAX` | 16, the longest tag |
| `FW_AES_VERSION` | 0 on a chip without the unit |
