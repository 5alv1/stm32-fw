/* flash_v2.c - F4: sectors of 16, 64 and 128 KB, programmed a word at a time. */
#include "flash_ll.h"

/* Only meaningful on chips whose chip.h says FW_FLASH_VERSION == 2; editors
 * show it greyed out (not as errors) when browsing with another chip. */
#if FW_FLASH_VERSION == 2 && FW_WORLD != FW_WORLD_S

#define BUSY   FLASH_SR_BSY
#define ERRORS (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR | FLASH_SR_OPERR)
/* FLASH_CR PSIZE: 2 = x32. */
#define PSIZE_WORD (2u << FLASH_CR_PSIZE_Pos)

void flash_ll_unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = FLASH_LL_KEY1;
        FLASH->KEYR = FLASH_LL_KEY2;
    }
}

/* The flash caches can still hold what was there before. */
static void flush_cache(uint32_t enable, uint32_t reset)
{
    if (FLASH->ACR & enable) {
        FLASH->ACR &= ~enable;
        FLASH->ACR |= reset;
        FLASH->ACR &= ~reset;
        FLASH->ACR |= enable;
    }
}

void flash_ll_lock(void)
{
    FLASH->CR |= FLASH_CR_LOCK;
    flush_cache(FLASH_ACR_ICEN, FLASH_ACR_ICRST);
    flush_cache(FLASH_ACR_DCEN, FLASH_ACR_DCRST);
}

/* Sectors 0-3 are 16 KB, 4 is 64 KB, the rest 128 KB (single-bank parts). */
static uint32_t sector_of(uint32_t off)
{
    return off < 0x10000u ? off / 0x4000u : off < 0x20000u ? 4u : 4u + off / 0x20000u;
}

uint32_t flash_ll_unit(uint32_t addr, uint32_t *size)
{
    uint32_t off = addr - FW_FLASH_BASE;
    *size = off < 0x10000u ? 0x4000u : off < 0x20000u ? 0x10000u : 0x20000u;
    return FW_FLASH_BASE + (off & ~(*size - 1u));
}

enum fw_status flash_ll_erase(uint32_t unit_start)
{
    FLASH->SR = ERRORS | FLASH_SR_EOP; /* write 1 to clear */
    FLASH->CR = (FLASH->CR & ~(FLASH_CR_SNB | FLASH_CR_PSIZE | FLASH_CR_PG)) | PSIZE_WORD |
                FLASH_CR_SER | (sector_of(unit_start - FW_FLASH_BASE) << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    enum fw_status st = flash_ll_wait(&FLASH->SR, BUSY, ERRORS);
    FLASH->CR &= ~(FLASH_CR_SER | FLASH_CR_SNB);
    return st;
}

enum fw_status flash_ll_program(uint32_t addr, const uint32_t *words)
{
    FLASH->SR = ERRORS | FLASH_SR_EOP;
    FLASH->CR = (FLASH->CR & ~FLASH_CR_PSIZE) | PSIZE_WORD | FLASH_CR_PG;
    *(volatile uint32_t *)(uintptr_t)addr = words[0];
    enum fw_status st = flash_ll_wait(&FLASH->SR, BUSY, ERRORS);
    FLASH->CR &= ~FLASH_CR_PG;
    return st;
}

#endif
