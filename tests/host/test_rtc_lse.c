/* drivers/rtc.c with a crystal as the source, and on a chip where this image
 * may not reset the backup domain: what test_rtc.c's build cannot reach. The
 * driver is compiled a second time here, under other names. */
#define CFG_RTC_CLOCK 1 /* RTC_CLK_LSE */
#include "fw.h"
#include "sim.h"

static int can_reset = 1;
#undef CHIP_RTC_CAN_RESET
#define CHIP_RTC_CAN_RESET can_reset

#define rtc_init        lse_init
#define rtc_is_set      lse_is_set
#define rtc_set         lse_set
#define rtc_get         lse_get
#define rtc_wake_setup  lse_wake_setup
#define rtc_wake_cancel lse_wake_cancel
#define rtc_alarm_setup lse_alarm_setup
#define rtc_alarm_cancel lse_alarm_cancel
#ifdef CHIP_RTC_ALARM_ISR
#undef CHIP_RTC_ALARM_ISR
#define CHIP_RTC_ALARM_ISR lse_alarm_isr
#endif
#undef CHIP_RTC_ISR
#define CHIP_RTC_ISR    lse_isr
#include "rtc.c"

static uint32_t polls, crystal_dies_after_reset;

/* The crystal is ready some hundred polls after it was switched on. */
static void hardware(void)
{
    if ((CHIP_RTC_BDCR & CHIP_RTC_LSEON) && !(CHIP_RTC_BDCR & CHIP_RTC_LSERDY)) {
        if (++polls == 300u) {
            HW(CHIP_RTC_BDCR) |= CHIP_RTC_LSERDY;
            polls = crystal_dies_after_reset ? 1000000u : 0u;
        }
    }
#if FW_RTC_VERSION == 1
    HW(RTC->ISR) |= RTC_ISR_INITF;
#else
    HW(RTC->ICSR) |= RTC_ICSR_INITF;
#endif
}

#define LSI_SELECTED ((uint32_t)2u << CHIP_RTC_SEL_POS)

int main(void)
{
    sim_hw = hardware;
    HW(RTC->PRER) = 0x007F00FFu; /* the reset value: no initialisation follows */

    /* Earlier firmware ran from the LSI: the reset that replaces it stops the
     * crystal, and it must be running again when rtc_init() returns. */
    HW(CHIP_RTC_BDCR) = LSI_SELECTED;
    CHECK(rtc_init() == FW_OK);
    CHECK((CHIP_RTC_BDCR & CHIP_RTC_SEL_MASK) == (uint32_t)RTC_CLK_LSE << CHIP_RTC_SEL_POS);
    CHECK(CHIP_RTC_BDCR & CHIP_RTC_LSERDY);

    /* It does not come back. */
    HW(CHIP_RTC_BDCR) = LSI_SELECTED;
    polls = 0;
    crystal_dies_after_reset = 1;
    CHECK(rtc_init() == FW_ERR_TIMEOUT);
    crystal_dies_after_reset = 0;

    /* No reset from here: nothing is touched. */
    can_reset = 0;
    HW(CHIP_RTC_BDCR) = LSI_SELECTED;
    CHECK(rtc_init() == FW_ERR_RANGE);
    CHECK(CHIP_RTC_BDCR == LSI_SELECTED);
    /* With no source selected there is nothing to reset. */
    HW(CHIP_RTC_BDCR) = 0u;
    polls = 0;
    CHECK(rtc_init() == FW_OK);
    return 0;
}
