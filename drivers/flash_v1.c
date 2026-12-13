/* flash_v1.c - F0: 1 or 2 KB pages, programmed a half-word at a time. */
#include "flash_ll.h"

/* Only meaningful on chips whose chip.h says FW_FLASH_VERSION == 1; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_FLASH_VERSION == 1 && FW_WORLD != FW_WORLD_S

#define BUSY   FLASH_SR_BSY
#define ERRORS (FLASH_SR_PGERR | FLASH_SR_WRPRTERR)

void flash_ll_unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = FLASH_LL_KEY1;
        FLASH->KEYR = FLASH_LL_KEY2;
    }
}

void flash_ll_lock(void)
{
    FLASH->CR |= FLASH_CR_LOCK;
}

uint32_t flash_ll_unit(uint32_t addr, uint32_t *size)
{
    *size = CHIP_FLASH_PAGE_SIZE;
    return addr & ~(CHIP_FLASH_PAGE_SIZE - 1u);
}

enum fw_status flash_ll_erase(uint32_t unit_start)
{
    FLASH->SR = ERRORS | FLASH_SR_EOP; /* write 1 to clear */
    FLASH->CR |= FLASH_CR_PER;
    FLASH->AR = unit_start;
    FLASH->CR |= FLASH_CR_STRT;
    enum fw_status st = flash_ll_wait(&FLASH->SR, BUSY, ERRORS);
    FLASH->CR &= ~FLASH_CR_PER;
    return st;
}

enum fw_status flash_ll_program(uint32_t addr, const uint32_t *words)
{
    FLASH->SR = ERRORS | FLASH_SR_EOP;
    FLASH->CR |= FLASH_CR_PG;
    *(volatile uint16_t *)(uintptr_t)addr = (uint16_t)words[0];
    enum fw_status st = flash_ll_wait(&FLASH->SR, BUSY, ERRORS);
    FLASH->CR &= ~FLASH_CR_PG;
    return st;
}

#endif
