/* rtc_v2.h - the RTC with SR and SCR (G0, L5, G5). */
#ifndef FW_RTC_V2_H
#define FW_RTC_V2_H

#include "fw.h"

#if FW_RTC_VERSION == 2 /* empty elsewhere, so an editor can open it */

#define RTC_LL_STATE RTC->ICSR
#define RTC_ICSR_INIT_BIT  RTC_ICSR_INIT
#define RTC_ICSR_INITF_BIT RTC_ICSR_INITF
#define RTC_ICSR_INITS_BIT RTC_ICSR_INITS

/* After INIT is cleared: entering init mode again within two RTC clocks can
 * corrupt the calendar (ES0448 2.12.5). ST's HAL waits for the shadow registers
 * to synchronise, which needs BYPSHAD off. With the registers unlocked. */
#define RTC_LL_AFTER_INIT()                              \
    do {                                                 \
        uint32_t bypass_ = RTC->CR & RTC_CR_BYPSHAD;     \
        RTC->CR &= ~RTC_CR_BYPSHAD;                      \
        RTC->ICSR &= ~RTC_ICSR_RSF;                      \
        (void)fw_wait_set(&RTC->ICSR, RTC_ICSR_RSF);     \
        RTC->CR |= bypass_;                              \
    } while (0)
#define RTC_LL_WAKE_IE        RTC_CR_WUTIE
#define RTC_LL_CLEAR_WAKEUP() (RTC->SCR = RTC_SCR_CWUTF)
#define RTC_LL_WUT_WRITABLE   RTC_ICSR_WUTWF
/* Alarm A: ALRMAR is written with ALRAE clear, and this RTC has no write flag
 * for it (ST's stm32l5xx_hal_rtc.c does not wait either). */
#define RTC_LL_CLEAR_ALARM() (RTC->SCR = RTC_SCR_CALRAF)
#define RTC_LL_ALARM_FLAG()  (RTC->SR & RTC_SR_ALRAF)
#define RTC_LL_WAKE_EXPIRED() (RTC->SR & RTC_SR_WUTF)

#endif

#endif
