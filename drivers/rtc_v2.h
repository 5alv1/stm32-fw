/* rtc_v2.h - the RTC with SR and SCR (G0, L5, G5). */
#ifndef FW_RTC_V2_H
#define FW_RTC_V2_H

#include "fw.h"

#if FW_RTC_VERSION == 2 /* empty elsewhere, so an editor can open it */

#define RTC_LL_STATE RTC->ICSR
#define RTC_ICSR_INIT_BIT  RTC_ICSR_INIT
#define RTC_ICSR_INITF_BIT RTC_ICSR_INITF
#define RTC_ICSR_INITS_BIT RTC_ICSR_INITS

#define RTC_LL_CLEAR_WAKEUP() (RTC->SCR = RTC_SCR_CWUTF)
#define RTC_LL_WUT_WRITABLE   RTC_ICSR_WUTWF
#define RTC_LL_WAKE_EXPIRED() (RTC->SR & RTC_SR_WUTF)

#endif

#endif
