/* secure/nsc.c - non-secure callable entry points (see include/nsc_api.h).
 *
 * Every entry is reached through an SG veneer in the NSC region. Anything a
 * caller passes in is untrusted: validate pointers with cmse_check_address_range()
 * before touching them. */
#include <arm_cmse.h>

#include "gpio.h"
#include "nsc_api.h"

static uint32_t calls;

__attribute__((cmse_nonsecure_entry)) void s_led_toggle(void)
{
    calls++;
    pin_toggle(PIN_LED_SECURE);
}

__attribute__((cmse_nonsecure_entry)) uint32_t s_call_count(void)
{
    return calls;
}
