/* usb.h - write any USB device: you supply the descriptors and, where the
 * default is not enough, callbacks. usb_serial.h is one device written on this.
 *
 *   static const struct usb_device my_device = {
 *       .device = device_descriptor,
 *       .configs = configurations,
 *       .configured = on_configured,   // start reading and writing here
 *       .received = on_received,
 *   };
 *   usb_init(&my_device, 2u);          // interrupt priority
 *
 * The core answers the standard requests from the descriptors and opens the
 * endpoints they declare. Every control request is offered to `control` first,
 * so class requests, vendor requests, other descriptor types and even the
 * standard requests are yours to answer.
 *
 * All callbacks run in the USB interrupt. The usb_* calls may be made from
 * them, from main, or from another interrupt. Device only, full speed only. */
#ifndef FW_USB_H
#define FW_USB_H

#include "status.h"

/* bmAttributes of an endpoint descriptor, bits 1:0 */
enum usb_ep_type { USB_XFER_CONTROL, USB_XFER_ISOCHRONOUS, USB_XFER_BULK, USB_XFER_INTERRUPT };

/* Descriptor types, for writing descriptors and for `value >> 8` of a
 * GET_DESCRIPTOR request. */
#define USB_DESC_DEVICE        1u
#define USB_DESC_CONFIGURATION 2u
#define USB_DESC_STRING        3u
#define USB_DESC_INTERFACE     4u
#define USB_DESC_ENDPOINT      5u

/* bmRequestType */
#define USB_REQ_IN        0x80u
#define USB_REQ_TYPE      0x60u /* mask, one of the next three */
#define USB_REQ_STANDARD  0x00u
#define USB_REQ_CLASS     0x20u
#define USB_REQ_VENDOR    0x40u
#define USB_REQ_RECIPIENT 0x1Fu /* mask, one of the next three */
#define USB_REQ_DEVICE    0u
#define USB_REQ_INTERFACE 1u
#define USB_REQ_ENDPOINT  2u

/* bRequest of the standard requests */
#define USB_GET_STATUS        0u
#define USB_CLEAR_FEATURE     1u
#define USB_SET_FEATURE       3u
#define USB_SET_ADDRESS       5u
#define USB_GET_DESCRIPTOR    6u
#define USB_SET_DESCRIPTOR    7u
#define USB_GET_CONFIGURATION 8u
#define USB_SET_CONFIGURATION 9u
#define USB_GET_INTERFACE     10u
#define USB_SET_INTERFACE     11u
#define USB_SYNCH_FRAME       12u

/* Helpers for writing descriptors as byte arrays. */
#define USB_LE16(v) (uint8_t)((v) & 0xFFu), (uint8_t)(((v) >> 8) & 0xFFu)
#define USB_DEVICE_DESC(usb_class, subclass, protocol, vid, pid, release,        \
                        manufacturer, product, serial, configurations)           \
    18u, USB_DESC_DEVICE, USB_LE16(0x0200u), usb_class, subclass, protocol, 64u,  \
    USB_LE16(vid), USB_LE16(pid), USB_LE16(release), manufacturer, product, serial, configurations
/* `total` is the size of the whole array, this descriptor included. `value` is
 * what the host selects it by (1 for the first). */
#define USB_CONFIG_DESC(total, interfaces, value, milliamps) \
    9u, USB_DESC_CONFIGURATION, USB_LE16(total), interfaces, value, 0u, 0x80u, (milliamps) / 2u
#define USB_INTERFACE_DESC(number, alt, endpoints, usb_class, subclass, protocol) \
    9u, USB_DESC_INTERFACE, number, alt, endpoints, usb_class, subclass, protocol, 0u
#define USB_ENDPOINT_DESC(address, type, packet, interval) \
    7u, USB_DESC_ENDPOINT, address, type, USB_LE16(packet), interval

/* One control request, as handed to `control`. */
struct usb_request {
    uint8_t type, request;         /* bmRequestType, bRequest */
    uint16_t value, index, length; /* wValue, wIndex, wLength */
    /* Data to the host: point `data` at it and set `len`. It must stay valid
     * until the transfer is over; `data` starts out as a 64-byte buffer you
     * may fill instead.
     * Data from the host: point `data` at where it goes and set `len` to the
     * room there (it starts out as those 64 bytes). */
    void *data;
    uint16_t len;
    /* false: the request has just arrived. true: only for a request with data
     * from the host, the second call: the `length` bytes are in `data`. */
    bool received;
};

enum usb_answer {
    USB_DEFAULT, /* not mine: the core handles a standard request, stalls the rest */
    USB_ACCEPT,  /* handled */
    USB_STALL,   /* refused */
    USB_LATER    /* handled, but it takes a while: usb_control_finish() ends it */
};

/* The device. Only `device` and `configs` are required; everything must stay
 * valid for as long as USB runs, so make it static. */
struct usb_device {
    const uint8_t *device;         /* the 18-byte device descriptor */
    const uint8_t *const *configs; /* as many as the device descriptor says, each
                                    * with its interfaces and endpoints */
    const char *const *strings;    /* string 1 onwards, ASCII; answer the request
                                    * in `control` for anything else */
    uint8_t string_count;

    enum usb_answer (*control)(struct usb_request *r);
    /* The host selected configuration `value`; 0: none (bus reset, unplugged).
     * Every transfer that was running is gone. */
    void (*configured)(uint8_t value);
    /* The host selected setting `alt` of `interface`. Its endpoints are new
     * ones: transfers on the old ones are gone. */
    void (*alt_setting)(uint8_t interface, uint8_t alt);
    void (*sent)(uint8_t ep);                  /* a usb_write() is complete */
    void (*received)(uint8_t ep, size_t len);  /* a usb_read() is complete */
    void (*suspended)(bool suspended);
    void (*frame)(void);                       /* every start of frame, 1 ms */
};

/* ------------------------------------------------------------- endpoints --
 * `ep` is the address from the endpoint descriptor: 0x01 is OUT 1 (host to
 * device), 0x81 is IN 1 (device to host). One transfer per endpoint at a time.
 * A transfer survives a suspend and a halt, and continues after them. */

/* Starts sending `len` bytes, split into packets. `data` must stay valid until
 * `sent` is called. A length of 0 sends an empty packet. No empty packet is
 * added by itself after a full last one.
 * false: not configured, suspended, no such endpoint, or one is still going. */
bool usb_write(uint8_t ep, const void *data, size_t len);
/* Starts receiving into `buf`. `received` is called when `size` bytes have
 * arrived or the host sent a short packet; on an isochronous endpoint, after
 * every packet. Make `size` a multiple of the packet size: what does not fit
 * is dropped. false: as for usb_write(). */
bool usb_read(uint8_t ep, void *buf, size_t size);
/* A transfer is running on this endpoint. */
bool usb_busy(uint8_t ep);
/* Drops the running transfer; its callback is not called. A packet the host
 * is taking at that moment may still go. */
void usb_cancel(uint8_t ep);
/* Halt the endpoint (it answers STALL until the host or usb_halt(ep, false)
 * ends it), or end a halt. */
void usb_halt(uint8_t ep, bool halt);
bool usb_halted(uint8_t ep);

/* ---------------------------------------------------------------- device -- */

/* A host has selected a configuration and the bus is not suspended. */
bool usb_configured(void);
/* The setting the host has selected for `interface`. */
uint8_t usb_alt(uint8_t interface);
/* The frame number of the last start of frame, 0..2047. */
uint16_t usb_frame(void);
/* Ends a request answered with USB_LATER. ok = false stalls it. For a request
 * with data for the host, pass the data; otherwise NULL, 0. */
void usb_control_finish(bool ok, const void *data, uint16_t len);
/* Wakes a suspended host, if it has allowed that (the configuration descriptor
 * must offer it: bmAttributes bit 5). Waits a few ms; call it from main. */
bool usb_wakeup(void);
/* Leave the bus, or join it again: the host sees an unplug or a plug. */
void usb_connect(bool on);

/* -------------------------------------------------------------- starting -- */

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

#define FW_USB_CHECK()                                                \
    FW_STATIC_ASSERT(FW_USB_VERSION != 0,                             \
                     "no USB device driver for this chip");           \
    FW_STATIC_ASSERT(CHIP_USB_CLOCK_OK, CHIP_USB_CLOCK_MSG);          \
    FW_CHECK_NS_IRQ(CHIP_USB_IRQN)

/* Attaches to the bus as `dev`. Call time_init() first. */
#define usb_init(dev, priority)       \
    do {                              \
        FW_USB_CHECK();               \
        usb_setup_device(dev, priority); \
    } while (0)

void usb_setup_device(const struct usb_device *dev, uint32_t priority); /* what usb_init() calls */

#endif
