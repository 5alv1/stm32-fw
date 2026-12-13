/* flash.c - range checks and the loops; the registers are in flash_v*.c. */
#include "flash_ll.h"

#if FW_WORLD != FW_WORLD_S

extern const uint8_t _image_end[]; /* linker script: end of code and .data image */

/* Inside the flash, and above the running program. */
static bool in_range(uint32_t addr, size_t len)
{
    return addr >= (uint32_t)(uintptr_t)_image_end && addr >= FW_FLASH_BASE &&
           len <= FW_FLASH_SIZE && addr - FW_FLASH_BASE <= FW_FLASH_SIZE - len;
}

enum fw_status flash_erase(uint32_t addr, size_t len)
{
    if (len == 0u) {
        return FW_OK;
    }
    if (!in_range(addr, len)) {
        return FW_ERR_RANGE;
    }
    /* The whole page goes, so it is its start that must be clear of the code. */
    uint32_t size;
    uint32_t first = flash_ll_unit(addr, &size);
    if (!in_range(first, size)) {
        return FW_ERR_RANGE;
    }
    uint32_t end = addr + (uint32_t)len;
    enum fw_status st = FW_OK;
    flash_ll_unlock();
    while (addr < end && st == FW_OK) {
        uint32_t start = flash_ll_unit(addr, &size);
        st = flash_ll_erase(start);
        addr = start + size;
    }
    flash_ll_lock();
    return st;
}

enum fw_status flash_write(uint32_t addr, const void *data, size_t len)
{
    if (addr % FLASH_WRITE_SIZE != 0u || !in_range(addr, len)) {
        return FW_ERR_RANGE;
    }
    const uint8_t *src = data;
    enum fw_status st = FW_OK;
    flash_ll_unlock();
    while (len != 0u && st == FW_OK) {
        uint32_t words[(FLASH_WRITE_SIZE + 3u) / 4u];
        uint8_t *bytes = (uint8_t *)words;
        size_t n = len < FLASH_WRITE_SIZE ? len : FLASH_WRITE_SIZE;
        for (size_t i = 0; i < FLASH_WRITE_SIZE; i++) {
            bytes[i] = i < n ? src[i] : 0xFFu;
        }
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        st = flash_ll_program(addr, words);
        __set_PRIMASK(primask);
        const volatile uint8_t *back = (const volatile uint8_t *)(uintptr_t)addr;
        for (size_t i = 0; st == FW_OK && i < n; i++) {
            if (back[i] != bytes[i]) {
                st = FW_ERR_FLASH;
            }
        }
        addr += FLASH_WRITE_SIZE;
        src += n;
        len -= n;
    }
    flash_ll_lock();
    return st;
}

#endif

void flash_read(uint32_t addr, void *data, size_t len)
{
    const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)addr;
    uint8_t *dst = data;
    for (size_t i = 0; i < len; i++) {
        dst[i] = src[i];
    }
}
