# CRC

`crc.h` computes the usual CRC-32 (the one of zlib, Ethernet and PNG) on the
chip's CRC unit.

| Function | Does |
|---|---|
| `uint32_t crc32(const void *data, size_t len)` | CRC-32 of `len` bytes; any alignment |

```c
if (crc32("123456789", 9u) != 0xCBF43926u) { /* the standard check value */ }
```

There is one unit, so don't call it from an interrupt and from the code that
interrupt can preempt. The F401's unit has no bit reversal: the driver mirrors
the words and does the last one to three bytes in software.

## Useful macros

| Macro | Gives |
|---|---|
| `CRC_CLK_ENABLE()` | Clocks the unit; `crc32` does it itself |
| `FW_CRC_VERSION` | 1: fixed unit (F4), 2: with bit reversal |
