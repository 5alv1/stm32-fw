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

/* After INIT is cleared: entering init mode again within two RTC clocks can
 * corrupt the calendar (ES0219 2.7.4, ES0287 2.8.4). Waiting for the shadow
 * registers to synchronise needs BYPSHAD off. With the registers unlocked. */
#define RTC_LL_AFTER_INIT()                              \
    do {                                                 \
        uint32_t bypass_ = RTC->CR & RTC_CR_BYPSHAD;     \
        RTC->CR &= ~RTC_CR_BYPSHAD;                      \
        rtc_ll_clear(RTC_ISR_RSF);                       \
        (void)fw_wait_set(&RTC->ISR, RTC_ISR_RSF);       \
        RTC->CR |= bypass_;                              \
    } while (0)

/* The interrupt enable and flag of what rtc_wake_after() uses; together they
 * are a source of the Standby wake-up flag. */
#ifdef RTC_CR_WUTE
#define RTC_LL_WAKE_IE   RTC_CR_WUTIE
#define RTC_LL_WAKE_FLAG RTC_ISR_WUTF
#else
#define RTC_LL_WAKE_IE   RTC_CR_ALRAIE
#define RTC_LL_WAKE_FLAG RTC_ISR_ALRAF
#endif

#define RTC_LL_CLEAR_ALARM() rtc_ll_clear(RTC_ISR_ALRAF)
#define RTC_LL_ALARM_FLAG()  (RTC->ISR & RTC_ISR_ALRAF)
/* ALRMAR may be written once ALRAE reads 0 here (RM0368/RM0360 ALRAWF). */
#define RTC_LL_ALARM_WRITABLE RTC_ISR_ALRAWF
#define RTC_LL_IE_ALL         (RTC_LL_WAKE_IE | RTC_CR_ALRAIE)
/* An interrupt source in `ie` whose flag is set: what ends Standby. */
#ifdef RTC_CR_WUTE
#define RTC_LL_FIRED(ie)                                                         \
    ((((ie) & RTC_CR_WUTIE) && (RTC->ISR & RTC_ISR_WUTF)) ||                     \
     (((ie) & RTC_CR_ALRAIE) && (RTC->ISR & RTC_ISR_ALRAF)))
#define RTC_LL_CLEAR_FIRED() rtc_ll_clear(RTC_ISR_WUTF | RTC_ISR_ALRAF)
#else
#define RTC_LL_FIRED(ie)     (((ie) & RTC_CR_ALRAIE) && (RTC->ISR & RTC_ISR_ALRAF))
#define RTC_LL_CLEAR_FIRED() rtc_ll_clear(RTC_ISR_ALRAF)
#endif
#ifdef RTC_CR_WUTE
#define RTC_LL_CLEAR_WAKEUP() rtc_ll_clear(RTC_ISR_WUTF)
#define RTC_LL_WUT_WRITABLE   RTC_ISR_WUTWF
#define RTC_LL_WAKE_EXPIRED() (RTC->ISR & RTC_ISR_WUTF)
#else
#define RTC_LL_WAKE_EXPIRED() (RTC->ISR & RTC_ISR_ALRAF)
#endif

#endif

#endif
