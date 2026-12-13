/* flash.h - keep data in the internal flash across resets.
 *
 *   flash_erase(FLASH_STORAGE_ADDR, sizeof settings);
 *   flash_write(FLASH_STORAGE_ADDR, &settings, sizeof settings);
 *   flash_read(FLASH_STORAGE_ADDR, &settings, sizeof settings);
 *
 * The linker keeps the last FLASH_STORAGE_SIZE bytes free of code (board.mk).
 * Erasing sets whole pages to 0xFF, and each place can be written once per
 * erase. See docs/hal/flash.md. */
#ifndef FW_FLASH_H
#define FW_FLASH_H

#include "status.h"

#ifndef CFG_FLASH_TIMEOUT_MS
#define CFG_FLASH_TIMEOUT_MS 5000u /* a 128 KB sector takes seconds */
#endif

#define FLASH_WRITE_SIZE   CHIP_FLASH_WRITE_SIZE
#define FLASH_STORAGE_SIZE FW_FLASH_STORAGE
#define FLASH_STORAGE_ADDR (FW_FLASH_BASE + FW_FLASH_SIZE - FW_FLASH_STORAGE)

/* Erases every page that holds a byte of [addr, addr + len). */
enum fw_status flash_erase(uint32_t addr, size_t len);
/* `addr` is a multiple of FLASH_WRITE_SIZE; the last unit is padded with 0xFF. */
enum fw_status flash_write(uint32_t addr, const void *data, size_t len);
void flash_read(uint32_t addr, void *data, size_t len);

#if FW_WORLD == FW_WORLD_S
/* The driver uses the non-secure flash registers. */
#define flash_erase(addr, len) \
    FW_STATIC_ASSERT(0, "flash_erase() is not available in a TrustZone secure image")
#define flash_write(addr, data, len) \
    FW_STATIC_ASSERT(0, "flash_write() is not available in a TrustZone secure image")
#endif

#endif
