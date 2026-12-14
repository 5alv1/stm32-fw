/* rtc_v1.h - the RTC with its flags in ISR (F0, F4). */
#ifndef FW_RTC_V1_H
#define FW_RTC_V1_H

#include "fw.h"

#if FW_RTC_VERSION == 1 /* empty elsewhere, so an editor can open it */

#define RTC_LL_STATE RTC->ISR /* INIT, INITF, INITS, the write-allowed flags */
#define RTC_ICSR_INIT_BIT  RTC_ISR_INIT
#define RTC_ICSR_INITF_BIT RTC_ISR_INITF
#define RTC_ICSR_INITS_BIT RTC_ISR_INITS

/* The flags clear when written 0; INIT keeps the value written. */
static inline void rtc_ll_clear(uint32_t flag)
{
    RTC->ISR = ~(flag | RTC_ISR_INIT) | (RTC->ISR & RTC_ISR_INIT);
}

#define RTC_LL_CLEAR_ALARM() rtc_ll_clear(RTC_ISR_ALRAF)
#ifdef RTC_CR_WUTE
#define RTC_LL_CLEAR_WAKEUP() rtc_ll_clear(RTC_ISR_WUTF)
#define RTC_LL_WUT_WRITABLE   RTC_ISR_WUTWF
#define RTC_LL_WAKE_EXPIRED() (RTC->ISR & RTC_ISR_WUTF)
#else
#define RTC_LL_WAKE_EXPIRED() (RTC->ISR & RTC_ISR_ALRAF)
#endif

#endif

#endif
