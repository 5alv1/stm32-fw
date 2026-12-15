/* Internal flash (drivers/flash*.c). The mapped flash is plain memory: writes
 * land in it, and the hardware hook below carries out erases. */
#include <string.h>
#include <unistd.h>

#include "flash_ll.h"
#include "sim.h"

#define PTR(a) ((uint8_t *)(uintptr_t)(a))

static uint32_t erases, erase_cr, fail_with;

/* Control and status registers under their family's names. */
#if FW_FLASH_VERSION == 3
#define CR      CHIP_FLASH_CR
#define SR      CHIP_FLASH_SR
#define LOCK    CHIP_FLASH_LOCK
#define STRT    CHIP_FLASH_STRT
#define KEYR    CHIP_FLASH_KEYR
#define WRPERR  (CHIP_FLASH_ERRORS & -CHIP_FLASH_ERRORS)
#else
#define CR      FLASH->CR
#define SR      FLASH->SR
#define LOCK    FLASH_CR_LOCK
#define STRT    FLASH_CR_STRT
#define KEYR    FLASH->KEYR
#if FW_FLASH_VERSION == 1
#define WRPERR  FLASH_SR_WRPRTERR
#else
#define WRPERR  FLASH_SR_WRPERR
#endif
#endif

static void hardware(void)
{
#if FW_FLASH_VERSION != 4 /* there SR is read-only and CCR clears it */
    HW(SR) = 0; /* flags clear when written with 1; memory does not do that */
#endif
    if (CR & STRT) {
        erases++;
        erase_cr = CR;
        HW(CR) &= ~STRT;
        if (fail_with) {
            HW(SR) = fail_with;
        }
    }
}

int main(void)
{
    const uint32_t at = FLASH_STORAGE_ADDR;
    static const char text[] = "settings that survive a reset";
    char back[sizeof text];

    sim_hw = hardware;
    HW(CR) = LOCK;
    CHECK(at % FLASH_WRITE_SIZE == 0u);

    CHECK(flash_write(at, text, sizeof text) == FW_OK);
    CHECK(KEYR == 0xCDEF89ABu); /* unlocked ... */
    CHECK(CR & LOCK);           /* ... and locked again */
    flash_read(at, back, sizeof back);
    CHECK(memcmp(back, text, sizeof text) == 0);
#ifdef STM32L552xx
    /* Erase and program need voltage range 0 or 1; after reset (and a clock at
     * 26 MHz or less) the chip is in range 2, so unlocking moves it to range 1.
     * Range 0 is left alone. */
    PWR->CR1 = (PWR->CR1 & ~PWR_CR1_VOS) | (2u << PWR_CR1_VOS_Pos);
    CHECK(flash_write(at, text, sizeof text) == FW_OK);
    CHECK(((PWR->CR1 & PWR_CR1_VOS) >> PWR_CR1_VOS_Pos) == 1u);
    PWR->CR1 &= ~PWR_CR1_VOS;
    CHECK(flash_erase(at, 1u) == FW_OK);
    CHECK(((PWR->CR1 & PWR_CR1_VOS) >> PWR_CR1_VOS_Pos) == 0u);
    erases = 0;
#endif
    /* The last unit is padded with erased bytes, and nothing beyond changes. */
    for (size_t i = sizeof text; i < sizeof text + 32u; i++) {
        CHECK(PTR(at)[i] == 0xFFu);
    }

#if FW_FLASH_VERSION == 3 && defined(FLASH_ACR_ICRST)
    /* G0: the instruction cache is flushed (disabled, reset, enabled again)
     * after an operation, and a cache that was off stays off. */
    HW(FLASH->ACR) |= FLASH_ACR_ICEN;
    CHECK(flash_erase(at, 1u) == FW_OK);
    CHECK((FLASH->ACR & (FLASH_ACR_ICEN | FLASH_ACR_ICRST)) == FLASH_ACR_ICEN);
    HW(FLASH->ACR) &= ~FLASH_ACR_ICEN;
    CHECK(flash_erase(at, 1u) == FW_OK);
    CHECK((FLASH->ACR & (FLASH_ACR_ICEN | FLASH_ACR_ICRST)) == 0u);
    erases = 0;
#endif
    CHECK(flash_erase(at, 1u) == FW_OK);
    CHECK(erases == 1u);
#if FW_FLASH_VERSION == 1
    CHECK(FLASH->AR == (at & ~(CHIP_FLASH_PAGE_SIZE - 1u)));
    CHECK(erase_cr & FLASH_CR_PER);
#elif FW_FLASH_VERSION == 2
    /* F401RE: 128 KB storage is sector 7. */
    CHECK(erase_cr & FLASH_CR_SER);
    CHECK((erase_cr & FLASH_CR_SNB) >> FLASH_CR_SNB_Pos == 7u);
#elif FW_FLASH_VERSION == 3
    CHECK(erase_cr & CHIP_FLASH_PER);
    CHECK((erase_cr & CHIP_FLASH_PAGE_FIELDS) == CHIP_FLASH_PAGE_SEL(at - FW_FLASH_BASE));
#else
    /* Second bank, its last page. */
    CHECK(erase_cr & FLASH_CR_PER);
    CHECK(erase_cr & FLASH_CR_BKSEL);
    CHECK((erase_cr & FLASH_CR_PNB) >> FLASH_CR_PNB_Pos == 31u);
#endif

    /* Erasing across a page boundary takes both pages. */
    erases = 0;
    CHECK(flash_erase(at - 1u, 2u) == FW_OK);
    CHECK(erases == 2u);

    /* The program (its image ends at 0x08004100 here) is never touched, not
     * even by an erase that starts above it in a page that holds it. */
    erases = 0;
    CHECK(flash_erase(0x08000000u, 16u) == FW_ERR_RANGE);
    CHECK(flash_erase(0x08004100u, 16u) == FW_ERR_RANGE);
    CHECK(flash_write(0x08000000u, text, sizeof text) == FW_ERR_RANGE);
    CHECK(flash_erase(FW_FLASH_BASE + FW_FLASH_SIZE - 1u, 2u) == FW_ERR_RANGE);
    CHECK(flash_write(FW_FLASH_BASE + FW_FLASH_SIZE, text, 1u) == FW_ERR_RANGE);
    CHECK(flash_write(at + 1u, text, 1u) == FW_ERR_RANGE); /* unaligned */
    CHECK(flash_erase(at, (size_t)-1) == FW_ERR_RANGE);
    CHECK(erases == 0u);

    /* A controller error is reported, and the lock is closed all the same. */
    fail_with = WRPERR;
    CHECK(flash_erase(at, 1u) == FW_ERR_FLASH);
    CHECK(CR & LOCK);
#if FW_FLASH_VERSION == 2
    /* F4: an operation error (OPERR) fails the operation too. */
    fail_with = FLASH_SR_OPERR;
    CHECK(flash_erase(at, 1u) == FW_ERR_FLASH);
    CHECK(CR & LOCK);
#endif

    /* A busy flag that never clears ends the wait, also while programming,
     * with interrupts masked and millis() standing still: SysTick's wrap flag
     * (plain memory here, so it stays set) counts instead. */
    static volatile uint32_t stuck = 1u;
    alarm(20); /* a wait that never ends fails the test */
    CHECK(flash_ll_wait(&stuck, 1u, 0u) == FW_ERR_TIMEOUT);
    HW(SysTick->CTRL) = SysTick_CTRL_COUNTFLAG_Msk;
    __disable_irq();
    CHECK(flash_ll_wait(&stuck, 1u, 0u) == FW_ERR_TIMEOUT);
    __enable_irq();
    return 0;
}
