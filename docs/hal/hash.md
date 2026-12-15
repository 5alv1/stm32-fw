# SHA-256 and HMAC (hash unit)

`hash.h` uses the hash unit of the L552 and G564. On other chips `hash_init()`
is a build error.

| Function | Does |
|---|---|
| `hash_init()` | Turns the unit on |
| `enum fw_status sha256(data, len, digest)` | SHA-256 of one buffer |
| `void sha256_start(void)` / `sha256_update(data, len)` | The same, piece by piece |
| `enum fw_status sha256_finish(digest)` | Gives the result |
| `enum fw_status hmac_sha256(key, key_len, data, len, mac)` | HMAC-SHA256, any key length |

```c
uint8_t digest[SHA256_SIZE];
hash_init();
sha256("abc", 3u, digest);                 /* ba7816bf... */

sha256_start();
sha256_update(header, sizeof header);
sha256_update(body, body_len);
sha256_finish(digest);

uint8_t mac[SHA256_SIZE];
hmac_sha256(key, sizeof key, msg, msg_len, mac);
```

There is one unit and it holds one message: it is not reentrant, and `sha256` or
`hmac_sha256` in the middle of a `sha256_start` ... `sha256_finish` loses it.
When checking a received MAC, compare all 32 bytes every time (no early exit),
so the time taken does not tell how much of it was right. The key stays wherever
the application keeps it; `hmac_sha256` only clears the unit's own state.

Checked on the L552 (with TrustZone, GCC and clang) against Python's `hashlib`
and `hmac` over every length up to 200 bytes and key lengths up to 131 (a megabyte
takes under 0.1 s), and `tests/hash_kat.c` checks the NIST and RFC 4231 answers,
including empty keys and messages (13 of 13 on 2026-12-15). Not yet run on the G564.

## Useful macros

| Macro | Gives |
|---|---|
| `SHA256_SIZE` | Bytes in a digest or MAC |
| `FW_HASH_VERSION` | 0 on a chip without the unit |
