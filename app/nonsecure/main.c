/* app/nonsecure/main.c - example application: blink, print, echo.
 *
 * The same file builds as a plain single image (no TrustZone) or as the
 * non-secure image of a TZ=1 build, where it also calls into the secure world. */
#include "clock.h"
#include "console.h"
#include "fw_time.h"
#include "gpio.h"

#if FW_WORLD == FW_WORLD_NS
#include "nsc_api.h"
#define WORLD_NAME "non-secure"
#else
#define WORLD_NAME "single image"
#endif

int main(void)
{
    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init(); /* with TrustZone the secure image already did this */
#endif
    pins_init();
    time_init();
    console_init();
    gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
    __enable_irq();

    console_puts("\n" BOARD_NAME " (" WORLD_NAME ") up, SYSCLK = ");
    console_put_u32(SYSCLK_HZ / 1000000u);
    console_puts(" MHz\nType to echo.\n");

    uint32_t last = millis();
    for (;;) {
        int c = console_getc();
        if (c >= 0) {
            console_putc((char)c);
        }
        if (millis() - last >= 500u) {
            last += 500u;
            pin_toggle(PIN_LED);
#if FW_WORLD == FW_WORLD_NS
            s_led_toggle();
            if (s_call_count() % 10u == 0) {
                console_puts("[secure calls: ");
                console_put_u32(s_call_count());
                console_puts("]\n");
            }
#endif
        }
        __WFI();
    }
}
