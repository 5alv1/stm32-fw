/* flash_v3.c - G0 and L5: pages, programmed a double word at a time. The
 * register and bit names come from chip.h (CHIP_FLASH_*). */
#include "flash_ll.h"

/* Only meaningful on chips whose chip.h says FW_FLASH_VERSION == 3; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_FLASH_VERSION == 3 && FW_WORLD != FW_WORLD_S

void flash_ll_unlock(void)
{
    CHIP_FLASH_PREPARE();
    if (CHIP_FLASH_CR & CHIP_FLASH_LOCK) {
        CHIP_FLASH_KEYR = FLASH_LL_KEY1;
        CHIP_FLASH_KEYR = FLASH_LL_KEY2;
    }
}

void flash_ll_lock(void)
{
    CHIP_FLASH_CR |= CHIP_FLASH_LOCK;
    CHIP_FLASH_CACHE_FLUSH(); /* after erase or program: stale lines (G0) */
}

uint32_t flash_ll_unit(uint32_t addr, uint32_t *size)
{
    *size = CHIP_FLASH_PAGE_SIZE();
    return addr & ~(*size - 1u);
}

/* Errors are cleared by writing them back; the wait also covers an operation
 * that was already running. */
static enum fw_status prepare(void)
{
    enum fw_status st = flash_ll_wait(&CHIP_FLASH_SR, CHIP_FLASH_BUSY, 0u);
    CHIP_FLASH_SR = CHIP_FLASH_ERRORS;
    return st;
}

enum fw_status flash_ll_erase(uint32_t unit_start)
{
    enum fw_status st = prepare();
    if (st != FW_OK) {
        return st;
    }
    CHIP_FLASH_CR = (CHIP_FLASH_CR & ~CHIP_FLASH_PAGE_FIELDS) |
                    CHIP_FLASH_PAGE_SEL(unit_start - FW_FLASH_BASE) | CHIP_FLASH_PER;
    CHIP_FLASH_CR |= CHIP_FLASH_STRT;
    st = flash_ll_wait(&CHIP_FLASH_SR, CHIP_FLASH_BUSY, CHIP_FLASH_ERRORS);
    CHIP_FLASH_CR &= ~(CHIP_FLASH_PER | CHIP_FLASH_PAGE_FIELDS);
    return st;
}

enum fw_status flash_ll_program(uint32_t addr, const uint32_t *words)
{
    enum fw_status st = prepare();
    if (st != FW_OK) {
        return st;
    }
    volatile uint32_t *dst = (volatile uint32_t *)(uintptr_t)addr;
    CHIP_FLASH_CR |= CHIP_FLASH_PG;
    dst[0] = words[0];
    __ISB(); /* the two halves must reach the flash in this order */
    dst[1] = words[1];
    st = flash_ll_wait(&CHIP_FLASH_SR, CHIP_FLASH_BUSY, CHIP_FLASH_ERRORS);
    CHIP_FLASH_CR &= ~CHIP_FLASH_PG;
    return st;
}

#endif
