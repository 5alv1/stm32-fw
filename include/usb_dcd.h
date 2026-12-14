/* usb_dcd.h - what a USB device controller driver does for usb_core.c.
 *
 * The driver (drivers/usb_<ip>.c) implements the usb_dcd_* calls and reports
 * the usb_event_* events, all of them from one interrupt. Everything above
 * this line is the same for every chip. Full speed only.
 *
 * `ep` is an endpoint address as in the descriptors: the number, plus 0x80 for
 * IN (device to host). */
#ifndef FW_USB_DCD_H
#define FW_USB_DCD_H

#include <stdbool.h>
#include <stdint.h>

#define USB_PACKET_SIZE 64u /* endpoint 0 and bulk */

enum usb_ep_type { USB_XFER_CONTROL, USB_XFER_ISOCHRONOUS, USB_XFER_BULK, USB_XFER_INTERRUPT };

/* ------------------------------------------------ the driver implements -- */

/* Clock, supply, interrupt at `priority`, then attach to the bus. */
void usb_dcd_init(uint32_t priority);
/* Called when SET_ADDRESS arrives, before its status packet is queued. The
 * driver writes the register when its hardware wants it: at once, or after
 * that packet has gone. A bus reset puts the address back to 0 by itself. */
void usb_dcd_set_address(uint8_t address);
/* A newly opened endpoint answers NAK, with data toggle DATA0. */
void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet);
void usb_dcd_ep_close_all(void); /* every endpoint but 0 */
/* Queues one packet of at most the endpoint's size; `len` may be 0. `data` is
 * copied before the call returns. usb_event_sent() follows. */
void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len);
/* Accepts one packet on an OUT endpoint; usb_event_received() follows. Until
 * then the endpoint answers NAK. */
void usb_dcd_ep_receive(uint8_t ep);
/* Stalling, and ending a stall, drop a transfer in progress. Ending one also
 * resets the data toggle. On endpoint 0 the next SETUP ends it. Sending or
 * receiving on a stalled endpoint is not allowed: on some controllers that
 * ends the stall. */
void usb_dcd_ep_stall(uint8_t ep, bool stall);

/* ------------------------------------------------- the driver reports ---- */

void usb_event_reset(void); /* bus reset */
void usb_event_setup(const uint8_t setup[8]);
void usb_event_received(uint8_t ep, const uint8_t *data, uint16_t len);
void usb_event_sent(uint8_t ep);
void usb_event_suspend(bool suspended); /* suspend and resume */

#endif
