/* flash_v4.c - G5: 8 KB pages in two banks, programmed 128 bits at a time. */
#include "flash_ll.h"

/* Only meaningful on chips whose chip.h says FW_FLASH_VERSION == 4; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_FLASH_VERSION == 4 && FW_WORLD != FW_WORLD_S

#define BUSY   (FLASH_SR_BSY | FLASH_SR_WBNE | FLASH_SR_DBNE)
#define ERRORS (FLASH_SR_WRPERR | FLASH_SR_PGSERR | FLASH_SR_STRBERR | FLASH_SR_INCERR)
#define CLEAR  (FLASH_CCR_EOP | FLASH_CCR_WRPERR | FLASH_CCR_PGSERR | FLASH_CCR_STRBERR | \
                FLASH_CCR_INCERR)
#define BANK_SIZE (FW_FLASH_SIZE / 2u)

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
    uint32_t off = unit_start - FW_FLASH_BASE;
    FLASH->CCR = CLEAR;
    FLASH->CR = (FLASH->CR & ~(FLASH_CR_PNB | FLASH_CR_BKSEL | FLASH_CR_PG)) | FLASH_CR_PER |
                (((off % BANK_SIZE) / CHIP_FLASH_PAGE_SIZE) << FLASH_CR_PNB_Pos) |
                (off >= BANK_SIZE ? FLASH_CR_BKSEL : 0u);
    FLASH->CR |= FLASH_CR_STRT;
    enum fw_status st = flash_ll_wait(&FLASH->SR, BUSY, ERRORS);
    FLASH->CR &= ~(FLASH_CR_PER | FLASH_CR_PNB | FLASH_CR_BKSEL);
    return st;
}

enum fw_status flash_ll_program(uint32_t addr, const uint32_t *words)
{
    volatile uint32_t *dst = (volatile uint32_t *)(uintptr_t)addr;
    FLASH->CCR = CLEAR;
    FLASH->CR |= FLASH_CR_PG;
    for (unsigned i = 0; i < 4u; i++) {
        dst[i] = words[i];
    }
    __DSB();
    enum fw_status st = flash_ll_wait(&FLASH->SR, BUSY, ERRORS);
    FLASH->CR &= ~FLASH_CR_PG;
    return st;
}

#endif
