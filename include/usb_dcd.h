/* usb_dcd.h - what a USB device controller driver does for usb_core.c.
 * Applications use usb.h; this is for porting to another controller.
 *
 * The driver (drivers/usb_<ip>.c) implements the usb_dcd_* calls and reports
 * the usb_event_* events, all of them from one interrupt. Everything above
 * this line is the same for every chip. Full speed only.
 *
 * `ep` is an endpoint address as in the descriptors: the number, plus 0x80 for
 * IN (device to host). */
#ifndef FW_USB_DCD_H
#define FW_USB_DCD_H

#include "usb.h"

#define USB_EP0_SIZE 64u
#define USB_EP_NUMBERS 8u /* the core tracks numbers 0..7; a controller may have fewer */

/* ------------------------------------------------ the driver implements -- */

/* Clock, supply, interrupt at `priority`, then attach to the bus. */
void usb_dcd_init(uint32_t priority);
void usb_dcd_connect(bool on); /* the pull-up on D+ */
/* Called when SET_ADDRESS arrives, before its status packet is queued. The
 * driver writes the register when its hardware wants it: at once, or after
 * that packet has gone. A bus reset puts the address back to 0 by itself. */
void usb_dcd_set_address(uint8_t address);
/* Reserves buffer space for an endpoint of the configuration being selected,
 * once per address, with the largest packet any alternate setting gives it.
 * false: the controller has no room or no such endpoint. Everything reserved
 * is given back by usb_dcd_ep_close_all(). */
bool usb_dcd_ep_alloc(uint8_t ep, enum usb_ep_type type, uint16_t packet);
/* A newly opened endpoint answers NAK (isochronous: nothing), with data toggle
 * DATA0. Endpoint 0 needs no usb_dcd_ep_alloc(). */
void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet);
/* Drops the transfer and stops answering. The reservation stays. */
void usb_dcd_ep_close(uint8_t ep);
void usb_dcd_ep_close_all(void); /* every endpoint but 0, and the reservations */
/* Queues one packet of at most the endpoint's size; `len` may be 0. `data` is
 * copied before the call returns. usb_event_sent() follows. */
void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len);
/* Accepts one packet on an OUT endpoint into `buf`, which stays valid until
 * usb_event_received(); of a longer packet the first `room` bytes are kept.
 * Until then the endpoint answers NAK (isochronous: the packet is lost). */
void usb_dcd_ep_receive(uint8_t ep, void *buf, uint16_t room);
/* Stalling, and ending a stall, drop a packet in progress. Ending one also
 * resets the data toggle. On endpoint 0 the next SETUP ends it. Sending or
 * receiving on a stalled endpoint is not allowed: on some controllers that
 * ends the stall. */
void usb_dcd_ep_stall(uint8_t ep, bool stall);
void usb_dcd_frames(bool on);   /* report usb_event_frame() */
void usb_dcd_wakeup(bool on);   /* start or stop driving resume on the bus */

/* ------------------------------------------------- the driver reports ---- */

void usb_event_reset(void); /* bus reset */
void usb_event_setup(const uint8_t setup[8]);
/* A packet for usb_dcd_ep_receive(); `len` bytes of it are in the buffer. */
void usb_event_received(uint8_t ep, uint16_t len);
void usb_event_sent(uint8_t ep);
/* An isochronous IN packet missed its frame and has been dropped. */
void usb_event_missed(uint8_t ep);
void usb_event_suspend(bool suspended); /* suspend and resume */
void usb_event_frame(uint16_t frame);

#endif
