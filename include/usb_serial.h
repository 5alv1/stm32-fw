/* usb_serial.h - the board as a serial port over USB (CDC-ACM). The host needs
 * no driver: on Linux it shows up as /dev/ttyACM*.
 *
 *   usb_serial_init(2u);                  // interrupt priority
 *   if (usb_serial_connected()) {
 *       usb_serial_write("hi\n", 3);
 *   }
 *   int c = usb_serial_getc();            // -1 if nothing is waiting
 *
 * Nothing is lost when the buffers are full: the host is made to wait. Call
 * time_init() first. Read from one place only, and do not write from an
 * interrupt that the USB interrupt cannot preempt. */
#ifndef FW_USB_SERIAL_H
#define FW_USB_SERIAL_H

#include <stddef.h>

#include "status.h"

#ifndef CFG_USB_SERIAL_RX_BUF
#define CFG_USB_SERIAL_RX_BUF 256u
#endif
#ifndef CFG_USB_SERIAL_TX_BUF
#define CFG_USB_SERIAL_TX_BUF 256u
#endif
/* The default IDs are pid.codes' test pair: for your own bench, not for
 * anything you hand out. */
#ifndef CFG_USB_VID
#define CFG_USB_VID 0x1209u
#endif
#ifndef CFG_USB_PID
#define CFG_USB_PID 0x0001u
#endif
#ifndef CFG_USB_MANUFACTURER /* at most 31 characters */
#define CFG_USB_MANUFACTURER "stm32-fw"
#endif
#ifndef CFG_USB_PRODUCT /* at most 31 characters */
#define CFG_USB_PRODUCT "stm32-fw USB serial port device"
#endif

/* chip.h sets this to the version of its controller driver. */
#ifndef FW_USB_VERSION
#define FW_USB_VERSION 0
#endif

#if FW_USB_VERSION == 0
#define CHIP_USB_IRQN      0
#define CHIP_USB_CLOCK_OK  1
#define CHIP_USB_CLOCK_MSG ""
#elif !defined(CHIP_USB_CLOCK_OK) /* the PC model of fuzz harnesses */
#define CHIP_USB_IRQN      0
#define CHIP_USB_CLOCK_OK  1
#define CHIP_USB_CLOCK_MSG ""
#endif

#define usb_serial_init(priority)                                     \
    do {                                                              \
        FW_STATIC_ASSERT(FW_USB_VERSION != 0,                         \
                         "no USB device driver for this chip");       \
        FW_STATIC_ASSERT(CHIP_USB_CLOCK_OK, CHIP_USB_CLOCK_MSG);      \
        FW_CHECK_NS_IRQ(CHIP_USB_IRQN);                               \
        usb_serial_setup(priority);                                   \
    } while (0)

void usb_serial_setup(uint32_t priority); /* what usb_serial_init() calls */
/* A host has set the device up and a program has the port open (DTR). */
bool usb_serial_connected(void);
/* Queues all of `data`. FW_ERR_NO_HOST without a host, FW_ERR_TIMEOUT if the
 * host stops reading for CFG_IO_TIMEOUT_MS. */
enum fw_status usb_serial_write(const void *data, size_t len);
/* Returns once the host has taken everything written. */
enum fw_status usb_serial_flush(void);
/* Fills the whole buffer, or returns FW_ERR_TIMEOUT. */
enum fw_status usb_serial_read(void *data, size_t len);
/* Returns a received byte, or -1 if none is waiting. */
int usb_serial_getc(void);

#endif
