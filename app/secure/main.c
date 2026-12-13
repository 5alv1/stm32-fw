/* app/secure/main.c - TrustZone secure image: set up the machine, partition it,
 * then hand control to the non-secure application. */
#include "clock.h"
#include "gpio.h"
#include "tz.h"

int main(void)
{
    board_early_init();
    clock_init(); /* RCC stays non-secure-accessible, but only we configure it */
    pins_init();  /* secure-owned pins only (world column = S) */
    tz_init();
    tz_start_nonsecure();
}
