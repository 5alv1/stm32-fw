/* flash_ll.h - what each flash controller version (flash_v*.c) does for
 * flash.c. The controller is unlocked around these calls, interrupts are
 * masked around flash_ll_program(). */
#ifndef FW_FLASH_LL_H
#define FW_FLASH_LL_H

#include "flash.h"

/* Keys of the control register lock (KEYR), the same on every STM32 here. */
#define FLASH_LL_KEY1 0x45670123u
#define FLASH_LL_KEY2 0xCDEF89ABu

void flash_ll_unlock(void);
void flash_ll_lock(void);
/* Start of the erase unit that holds `addr`; its size goes to *size. */
uint32_t flash_ll_unit(uint32_t addr, uint32_t *size);
enum fw_status flash_ll_erase(uint32_t unit_start);
/* Program FLASH_WRITE_SIZE bytes at an address aligned to that. */
enum fw_status flash_ll_program(uint32_t addr, const uint32_t *words);

/* Wait for the controller. An erase can stall the CPU for seconds, so this has
 * its own timeout. */
static inline enum fw_status flash_ll_wait(const volatile uint32_t *sr, uint32_t busy,
                                           uint32_t errors)
{
    uint32_t start = millis();
    while (*sr & busy) {
        if (millis() - start >= CFG_FLASH_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return (*sr & errors) ? FW_ERR_FLASH : FW_OK;
}

#endif
