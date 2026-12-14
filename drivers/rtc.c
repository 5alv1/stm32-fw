/* rtc.c - calendar and wake-up (see rtc.h). Parts without a wake-up timer
 * (F030) use alarm A instead. */
#include "rtc.h"

#if FW_RTC_VERSION == 1
#include "rtc_v1.h"
#else
#include "rtc_v2.h"
#endif

#if CFG_RTC_CLOCK == RTC_CLK_LSE
#define PREDIV_A 127u /* 32768 Hz / 128 / 256 = 1 Hz */
#define PREDIV_S 255u
#elif CFG_RTC_CLOCK == RTC_CLK_LSI
#define PREDIV_A 124u
#define PREDIV_S (CHIP_LSI_HZ / (PREDIV_A + 1u) - 1u)
FW_STATIC_ASSERT(CHIP_LSI_HZ % (PREDIV_A + 1u) == 0u, "no 1 Hz from this LSI");
#else
#error "CFG_RTC_CLOCK must be RTC_CLK_LSI or RTC_CLK_LSE"
#endif
#define PRER_VALUE (PREDIV_A << 16 | PREDIV_S)

#define CR_WUCKSEL_1HZ (4u) /* CR.WUCKSEL: the calendar's 1 Hz clock */

static void (*wake_handler)(void);

static void unlock(void)
{
    RTC->WPR = 0xCAu;
    RTC->WPR = 0x53u;
}

static void lock(void)
{
    RTC->WPR = 0xFFu;
}

/* Binary to BCD and back without a divide (Cortex-M0 has none). */
static uint32_t to_bcd(uint32_t value)
{
    uint32_t tens = 0;
    for (; value >= 10u; value -= 10u) {
        tens++;
    }
    return tens << 4 | value;
}

static uint32_t from_bcd(uint32_t bcd)
{
    return (bcd >> 4) * 10u + (bcd & 15u);
}

static enum fw_status enter_init(void)
{
    RTC_LL_STATE |= RTC_ICSR_INIT_BIT;
    return fw_wait_set(&RTC_LL_STATE, RTC_ICSR_INITF_BIT);
}

static void leave_init(void)
{
    RTC_LL_STATE &= ~RTC_ICSR_INIT_BIT;
}

enum fw_status rtc_init(void)
{
    CHIP_RTC_UNLOCK_BACKUP();
#if CFG_RTC_CLOCK == RTC_CLK_LSE
    CHIP_RTC_BDCR |= CHIP_RTC_LSEON;
    /* A crystal takes up to two seconds to start. */
    uint32_t start = millis();
    while (!(CHIP_RTC_BDCR & CHIP_RTC_LSERDY)) {
        if (millis() - start >= 5000u) {
            return FW_ERR_TIMEOUT;
        }
    }
#else
    CHIP_RTC_LSI_REG |= CHIP_RTC_LSION;
    if (fw_wait_set(&CHIP_RTC_LSI_REG, CHIP_RTC_LSIRDY) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
#endif
    /* The clock selection can only be changed by resetting the backup domain. */
    uint32_t selected = CHIP_RTC_BDCR & CHIP_RTC_SEL_MASK;
    if (selected != (uint32_t)CFG_RTC_CLOCK << CHIP_RTC_SEL_POS) {
        if (selected != 0u) {
            uint32_t keep = CHIP_RTC_BDCR & CHIP_RTC_KEEP;
            CHIP_RTC_BDCR |= CHIP_RTC_BDRST;
            CHIP_RTC_BDCR &= ~CHIP_RTC_BDRST;
            CHIP_RTC_BDCR |= keep;
        }
        CHIP_RTC_BDCR |= (uint32_t)CFG_RTC_CLOCK << CHIP_RTC_SEL_POS;
    }
    CHIP_RTC_BDCR |= CHIP_RTC_RTCEN;

    unlock();
    RTC->CR |= RTC_CR_BYPSHAD; /* reads need no resynchronisation after Stop */
    enum fw_status status = FW_OK;
    if (RTC->PRER != PRER_VALUE) {
        status = enter_init();
        if (status == FW_OK) {
            RTC->PRER = PRER_VALUE;
        }
        leave_init();
    }
    lock();
    return status;
}

bool rtc_is_set(void)
{
    return RTC_LL_STATE & RTC_ICSR_INITS_BIT; /* the year is not 2000 */
}

static bool valid(const struct rtc_time *t)
{
    static const uint8_t days[12] = {31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u};
    if (t->year < 2001u || t->year > 2099u || t->month < 1u || t->month > 12u || t->day < 1u) {
        return false;
    }
    uint32_t last = days[t->month - 1u] + (t->month == 2u && (t->year & 3u) == 0u ? 1u : 0u);
    return t->day <= last && t->hour < 24u && t->minute < 60u && t->second < 60u;
}

static uint32_t time_register(uint32_t hour, uint32_t minute, uint32_t second)
{
    return to_bcd(hour) << RTC_TR_HU_Pos | to_bcd(minute) << RTC_TR_MNU_Pos | to_bcd(second);
}

enum fw_status rtc_set(const struct rtc_time *t)
{
    if (!valid(t)) {
        return FW_ERR_RANGE;
    }
    unlock();
    enum fw_status status = enter_init();
    if (status == FW_OK) {
        RTC->TR = time_register(t->hour, t->minute, t->second);
        /* The weekday is not used, but 0 is not a legal one. */
        RTC->DR = to_bcd(t->year - 2000u) << RTC_DR_YU_Pos | 1u << RTC_DR_WDU_Pos |
                  to_bcd(t->month) << RTC_DR_MU_Pos | to_bcd(t->day);
    }
    leave_init();
    lock();
    return status;
}

void rtc_get(struct rtc_time *t)
{
    uint32_t tr, dr;
    do { /* without shadow registers a second may tick between the reads */
        tr = RTC->TR;
        dr = RTC->DR;
    } while (tr != RTC->TR);
    t->hour = (uint8_t)from_bcd(tr >> RTC_TR_HU_Pos & 0x3Fu);
    t->minute = (uint8_t)from_bcd(tr >> RTC_TR_MNU_Pos & 0x7Fu);
    t->second = (uint8_t)from_bcd(tr & 0x7Fu);
    t->year = (uint16_t)(2000u + from_bcd(dr >> RTC_DR_YU_Pos & 0xFFu));
    t->month = (uint8_t)from_bcd(dr >> RTC_DR_MU_Pos & 0x1Fu);
    t->day = (uint8_t)from_bcd(dr & 0x3Fu);
}

/* Disarms, with the registers already unlocked. */
static void disarm(void)
{
#ifdef RTC_CR_WUTE
    RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
    RTC_LL_CLEAR_WAKEUP();
#else
    RTC->CR &= ~(RTC_CR_ALRAE | RTC_CR_ALRAIE);
    RTC_LL_CLEAR_ALARM();
#endif
    CHIP_RTC_EXTI_CLEAR();
    /* The flag outlives a reset (backup domain), so the interrupt may be
     * pending in the NVIC even though nobody enabled it yet. */
    NVIC_ClearPendingIRQ(CHIP_RTC_IRQN);
}

void rtc_wake_cancel(void)
{
    unlock();
    disarm();
    lock();
}

enum fw_status rtc_wake_setup(uint32_t seconds, uint32_t priority, void (*handler)(void))
{
    if (seconds == 0u || seconds > RTC_WAKE_MAX) {
        return FW_ERR_RANGE;
    }
    unlock();
    disarm();
    wake_handler = handler;
    enum fw_status status;
#ifdef RTC_CR_WUTE
    status = fw_wait_set(&RTC_LL_STATE, RTC_LL_WUT_WRITABLE);
    if (status == FW_OK) {
        disarm(); /* it may have expired once more while stopping */
        RTC->WUTR = seconds - 1u;
        RTC->CR = (RTC->CR & ~RTC_CR_WUCKSEL) | CR_WUCKSEL_1HZ;
        RTC->CR |= RTC_CR_WUTE | RTC_CR_WUTIE;
    }
#else
    status = fw_wait_set(&RTC_LL_STATE, RTC_ISR_ALRAWF);
    if (status == FW_OK) {
        /* The time of day `seconds` from now; the date is not compared. */
        struct rtc_time now;
        rtc_get(&now);
        uint32_t at = now.hour * 3600u + now.minute * 60u + now.second + seconds;
        if (at >= 86400u) {
            at -= 86400u;
        }
        uint32_t hour = 0, minute = 0;
        for (; at >= 3600u; at -= 3600u) {
            hour++;
        }
        for (; at >= 60u; at -= 60u) {
            minute++;
        }
        RTC->ALRMAR = RTC_ALRMAR_MSK4 | time_register(hour, minute, at);
        RTC->ALRMASSR = 0u; /* whole seconds */
        RTC->CR |= RTC_CR_ALRAE | RTC_CR_ALRAIE;
    }
#endif
    lock();
    if (status == FW_OK) {
        CHIP_RTC_EXTI_ENABLE();
        NVIC_SetPriority(CHIP_RTC_IRQN, priority);
        NVIC_EnableIRQ(CHIP_RTC_IRQN);
    }
    return status;
}

/* Weak, like the other drivers' handlers; see tim.c. */
void CHIP_RTC_ISR(void);
__attribute__((weak)) void CHIP_RTC_ISR(void)
{
    rtc_wake_cancel(); /* once only */
    if (wake_handler) {
        wake_handler();
    }
}
