/* nsc_api.h - functions the secure image exports to the non-secure one.
 *
 * The secure side defines them with __attribute__((cmse_nonsecure_entry)).
 * Linking the secure image produces build/<board>/secure_nsc.o, an import
 * library holding only their gateway addresses; the non-secure image links
 * against it and calls these like ordinary functions. */
#ifndef NSC_API_H
#define NSC_API_H

#include <stdint.h>

/* Toggle the LED that only the secure world may drive (BOARD_SECURE_LED;
 * boards without one just count the call). */
void s_led_toggle(void);

/* Number of secure calls so far. */
uint32_t s_call_count(void);

#endif
