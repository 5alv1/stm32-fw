/* usb_echo.c - hardware test of the USB serial port: what arrives on
 * /dev/ttyACM* comes back; the console reports the connection.
 *
 *   make BOARD=nucleo_l552ze_q TZ=1 APP_SRCS=tests/usb_echo.c */
#include "clock.h"
#include "console.h"
#include "fw_time.h"
#include "gpio.h"
#include "usb_serial.h"

int main(void)
{
    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init(); /* with TrustZone the secure image already did this */
#endif
    pins_init();
    time_init();
    console_init();
    __enable_irq();
    usb_serial_init(2u);
    console_puts("\n" BOARD_NAME ": USB serial echo\n");

    bool was = false;
    uint32_t total = 0;
    for (;;) {
        uint8_t block[64];
        size_t n = 0;
        int c;
        while (n < sizeof block && (c = usb_serial_getc()) >= 0) {
            block[n++] = (uint8_t)c;
        }
        if (n != 0u) {
            enum fw_status status = usb_serial_write(block, n);
            total += n;
            if (status != FW_OK) {
                console_puts("write failed: ");
                console_put_u32(status);
                console_puts("\n");
            }
        }
        if (usb_serial_connected() != was) {
            was = !was;
            console_puts(was ? "port opened\n" : "port closed, echoed ");
            if (!was) {
                console_put_u32(total);
                console_puts(" bytes\n");
            }
        }
    }
}
