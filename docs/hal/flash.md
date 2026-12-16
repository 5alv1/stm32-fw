# Flash storage

`flash.h`: keep data in the chip's internal flash across resets and reflashing.

| Function | Does |
|---|---|
| `enum fw_status flash_erase(uint32_t addr, size_t len)` | Erases every page holding a byte of the range |
| `enum fw_status flash_write(uint32_t addr, const void *data, size_t len)` | Writes, then reads back |
| `void flash_read(uint32_t addr, void *data, size_t len)` | Copies out |

```c
struct settings {
    uint32_t magic;
    uint32_t speed;
} s;

flash_read(FLASH_STORAGE_ADDR, &s, sizeof s);
if (s.magic != 0x5E77u) {                      /* erased flash reads 0xFF */
    s = (struct settings){0x5E77u, 100u};
}

s.speed++;
flash_erase(FLASH_STORAGE_ADDR, sizeof s);
flash_write(FLASH_STORAGE_ADDR, &s, sizeof s);
```

## The storage area

The linker keeps the last `FLASH_STORAGE_SIZE` bytes of flash free of code.
Each board sets the size in `board.mk`, normally one erase unit; override it
with `make FLASH_STORAGE=0x2000`. Use whole erase units.

| Board | Size | Erase unit there |
|---|---|---|
| NUCLEO-F030R8 | 1 KB | 1 KB page |
| NUCLEO-F401RE | 128 KB | last sector, 128 KB |
| NUCLEO-G071RB | 2 KB | 2 KB page |
| NUCLEO-L552ZE-Q | 4 KB | 2 KB page (4 KB if `DBANK=0`) |
| NUCLEO-G564RE | 8 KB | 8 KB page |

## Rules

- Erase before writing again. Write each `FLASH_WRITE_SIZE` unit once per erase.
- The address of a write is a multiple of `FLASH_WRITE_SIZE`: 2 bytes on F0, 4
  on F4, 8 on G0 and L5, 16 on G5. A shorter tail is padded with `0xFF`.
- Addresses inside the running program are refused with `FW_ERR_RANGE`.
- The CPU stalls while the flash is busy, so interrupts are late. An erase can
  take seconds (F4 sectors): feed a watchdog first and allow for it.
- A reset or power loss during an erase or write leaves partial data. Store a
  checksum, or keep two copies in two pages.
- **G0, L5, G5: a torn write can fault on read.** These flashes have ECC. A
  power loss or reset in the middle of programming a flash word (or of an erase)
  can leave a double ECC error there, and reading that word raises an NMI
  (RM0444, RM0438, RM0514 7.9.10), in `flash_read` or any other load, before
  your code has a byte to check a checksum against. It happens again after
  every reset, so a program that reads its settings at boot stays down. If the
  data must survive power cuts, define `NMI_Handler` (the default one does not
  return): when `ECCD` is set (`FLASH->ECCR` on G0 and L5, also `ECCD2` on L5;
  `FLASH->ECCDETR` on G5), clear it by writing 1, note it in a `volatile` flag
  and return; on G5 also invalidate the instruction cache. Clear the flag before
  reading a copy and check it after: if it is set, drop that copy, use the other
  one and erase the bad page. An NMI without `ECCD` is something else (the clock
  security system, for one). With TrustZone the NMI is taken by the secure image
  unless that has handed it over (`SCB_AIRCR.BFHFNMINS`). F0 and F4 have no ECC.
- Flash wears out: the datasheet gives the erase cycles (typically 10 000). Do
  not write in a fast loop.
- F4 programs 32 bits at a time, which needs a supply of at least 2.7 V.
- L5: erase and program need voltage range 0 or 1 (RM0438 6.3.5), and the chip
  starts in range 2, which `clock_init` keeps at 26 MHz and below. Unlocking
  the flash therefore moves range 2 to range 1 (waiting for `VOSF`) and leaves
  it there, so a program at 26 MHz or less draws a little more current after
  its first flash call. In the non-secure image this works unless the secure
  side has made the system clock selection secure (`RCC_SECCFGR.CKSYSSEC`).
- F4: the flash write is checked by reading the bytes back. RM0368 3.5.4: a
  write that concerns data in the data cache "modifies the data in the flash
  memory and the data in the cache", and an erase is followed by a cache flush
  when the flash is locked, so the read-back cannot see a stale line.
- L5 and G5 with swapped banks (`SWAP_BANK`) are not handled.
- TrustZone: available in the non-secure image (and without TrustZone), not in
  the secure one.

## Useful macros

| Name | Gives |
|---|---|
| `FLASH_STORAGE_ADDR` | First address of the storage area |
| `FLASH_STORAGE_SIZE` | Its size |
| `FLASH_WRITE_SIZE` | Alignment and unit of a write |
| `CFG_FLASH_TIMEOUT_MS` | Longest wait for an erase or write (5000) |
