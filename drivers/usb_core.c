/* usb_core.c - USB device enumeration and control transfers. No registers: a
 * controller driver is underneath (usb_dcd.h), one device class on top
 * (usb_class.h). */
#include <stddef.h>

#include "usb_class.h"
#include "usb_dcd.h"

/* bmRequestType */
#define DIR_IN         0x80u
#define TYPE_MASK      0x60u
#define TYPE_STANDARD  0x00u
#define TYPE_CLASS     0x20u
#define RECIPIENT_MASK 0x1Fu
#define TO_DEVICE      0u
#define TO_INTERFACE   1u
#define TO_ENDPOINT    2u

/* bRequest */
#define GET_STATUS        0u
#define CLEAR_FEATURE     1u
#define SET_FEATURE       3u
#define SET_ADDRESS       5u
#define GET_DESCRIPTOR    6u
#define GET_CONFIGURATION 8u
#define SET_CONFIGURATION 9u
#define GET_INTERFACE     10u
#define SET_INTERFACE     11u

/* descriptor types */
#define DESC_DEVICE        1u
#define DESC_CONFIGURATION 2u
#define DESC_STRING        3u
#define DESC_INTERFACE     4u
#define DESC_ENDPOINT      5u

enum stage { IDLE, DATA_IN, DATA_OUT, STATUS_IN, STATUS_OUT };

static struct {
    struct usb_setup setup;
    enum stage stage;
    const uint8_t *next; /* data still to send */
    uint16_t left, got;
    bool zlp;            /* end the data with an empty packet */
    uint8_t configuration;
    bool suspended;
    uint32_t halted;     /* one bit per endpoint, IN in the upper half */
    uint8_t buf[USB_PACKET_SIZE];
} dev;

static uint32_t halt_bit(uint8_t ep)
{
    return 1u << ((ep & 0x0Fu) + (ep & DIR_IN ? 16u : 0u));
}

bool usb_core_configured(void)
{
    return dev.configuration != 0u && !dev.suspended;
}

bool usb_core_halted(uint8_t ep)
{
    return (dev.halted & halt_bit(ep)) != 0u;
}

static bool has_endpoint(uint16_t ep)
{
    const uint8_t *d = usb_class_configuration;
    uint32_t total = d[2] | (uint32_t)d[3] << 8;
    for (uint32_t i = 0; i < total; i += d[i]) {
        if (d[i + 1u] == DESC_ENDPOINT && d[i + 2u] == ep) {
            return true;
        }
    }
    return false;
}

static void stall(void)
{
    dev.stage = IDLE;
    usb_dcd_ep_stall(DIR_IN, true);
    usb_dcd_ep_stall(0u, true);
}

static void send_status(void)
{
    dev.stage = STATUS_IN;
    usb_dcd_ep_send(DIR_IN, NULL, 0u);
}

static void send_chunk(void)
{
    uint16_t n = dev.left < USB_PACKET_SIZE ? dev.left : (uint16_t)USB_PACKET_SIZE;
    if (n < USB_PACKET_SIZE) {
        dev.zlp = false; /* a short packet ends the data by itself */
    }
    usb_dcd_ep_send(DIR_IN, dev.next, n);
    dev.next += n;
    dev.left -= n;
}

/* String descriptor `index` in dev.buf; its length, or 0 if there is none. */
static uint16_t string_descriptor(uint8_t index)
{
    uint32_t n = 2u;
    if (index == 0u) {
        dev.buf[n++] = 0x09u; /* English (US) */
        dev.buf[n++] = 0x04u;
    } else if (index <= usb_class_string_count) {
        for (const char *s = usb_class_strings[index - 1u]; *s && n < sizeof dev.buf; s++) {
            dev.buf[n++] = (uint8_t)*s; /* ASCII to UTF-16 */
            dev.buf[n++] = 0u;
        }
    } else {
        return 0u;
    }
    dev.buf[0] = (uint8_t)n;
    dev.buf[1] = DESC_STRING;
    return (uint16_t)n;
}

static bool get_descriptor(const struct usb_setup *s, const uint8_t **data, uint16_t *len)
{
    uint8_t index = (uint8_t)s->value;
    switch (s->value >> 8) {
    case DESC_DEVICE:
        *data = usb_class_device;
        *len = usb_class_device[0];
        return true;
    case DESC_CONFIGURATION:
        if (index != 0u) {
            return false;
        }
        *data = usb_class_configuration;
        *len = (uint16_t)(usb_class_configuration[2] | usb_class_configuration[3] << 8);
        return true;
    case DESC_STRING:
        *len = string_descriptor(index);
        return *len != 0u;
    default: /* device qualifier and the like: this is a full-speed device */
        return false;
    }
}

/* Back to the default state: not halted, data toggle DATA0, nothing queued. */
static void endpoint_reset(uint8_t ep)
{
    dev.halted &= ~halt_bit(ep);
    usb_dcd_ep_stall(ep, false);
    usb_class_halt_cleared(ep);
}

/* SET_INTERFACE resets the endpoints of that interface (USB 2.0 9.1.1.5). */
static void interface_reset(uint16_t interface)
{
    const uint8_t *d = usb_class_configuration;
    uint32_t total = d[2] | (uint32_t)d[3] << 8;
    bool ours = false;
    for (uint32_t i = 0; i < total; i += d[i]) {
        if (d[i + 1u] == DESC_INTERFACE) {
            ours = d[i + 2u] == interface;
        } else if (ours && d[i + 1u] == DESC_ENDPOINT) {
            endpoint_reset(d[i + 2u]);
        }
    }
}

/* Halting an endpoint and ending it (ENDPOINT_HALT is the only feature here;
 * there is no remote wake-up). */
static bool endpoint_feature(const struct usb_setup *s, bool set)
{
    uint8_t ep = (uint8_t)s->index;
    if ((s->type & RECIPIENT_MASK) != TO_ENDPOINT || s->value != 0u || s->index > 0xFFu) {
        return false;
    }
    if ((ep & 0x7Fu) == 0u) {
        return true;
    }
    if (dev.configuration == 0u || !has_endpoint(ep)) {
        return false;
    }
    if (set) {
        dev.halted |= halt_bit(ep);
        usb_dcd_ep_stall(ep, true);
    } else {
        endpoint_reset(ep);
    }
    return true;
}

/* A standard request. With data for the host, sets *data and *len. */
static bool standard_request(const struct usb_setup *s, const uint8_t **data, uint16_t *len)
{
    uint8_t recipient = s->type & RECIPIENT_MASK;
    bool in = s->type & DIR_IN;
    bool interface_ok = dev.configuration != 0u && s->index < usb_class_configuration[4];

    switch (s->request) {
    case GET_STATUS: /* bus powered, so the device itself reports 0 */
        if (!in) {
            return false;
        }
        dev.buf[0] = dev.buf[1] = 0u;
        *len = 2u;
        if (recipient == TO_DEVICE) {
            return true;
        }
        if (recipient == TO_INTERFACE) {
            return interface_ok;
        }
        if (recipient != TO_ENDPOINT || s->index > 0xFFu) {
            return false;
        }
        if ((s->index & 0x7Fu) == 0u) {
            return true;
        }
        dev.buf[0] = (dev.halted & halt_bit((uint8_t)s->index)) != 0u;
        return dev.configuration != 0u && has_endpoint(s->index);
    case CLEAR_FEATURE:
    case SET_FEATURE:
        return !in && s->length == 0u && endpoint_feature(s, s->request == SET_FEATURE);
    case SET_ADDRESS:
        if (in || recipient != TO_DEVICE || s->length != 0u || s->value > 127u) {
            return false;
        }
        usb_dcd_set_address((uint8_t)s->value);
        return true;
    case GET_DESCRIPTOR:
        return in && recipient == TO_DEVICE && get_descriptor(s, data, len);
    case GET_CONFIGURATION:
        dev.buf[0] = dev.configuration;
        *len = 1u;
        return in && recipient == TO_DEVICE;
    case SET_CONFIGURATION:
        if (in || recipient != TO_DEVICE || s->length != 0u ||
            (s->value != 0u && s->value != usb_class_configuration[5])) {
            return false;
        }
        usb_dcd_ep_close_all();
        dev.halted = 0u;
        dev.configuration = (uint8_t)s->value;
        if (s->value != 0u) {
            usb_class_configure();
        } else {
            usb_class_reset();
        }
        return true;
    case GET_INTERFACE: /* no alternate settings */
        dev.buf[0] = 0u;
        *len = 1u;
        return in && recipient == TO_INTERFACE && interface_ok;
    case SET_INTERFACE:
        if (in || recipient != TO_INTERFACE || s->length != 0u || s->value != 0u ||
            !interface_ok) {
            return false;
        }
        interface_reset(s->index);
        return true;
    default:
        return false;
    }
}

void usb_event_reset(void)
{
    dev.stage = IDLE;
    dev.configuration = 0u;
    dev.suspended = false;
    dev.halted = 0u;
    usb_class_reset();
    usb_dcd_ep_close_all();
    usb_dcd_ep_open(0u, USB_XFER_CONTROL, USB_PACKET_SIZE);
    usb_dcd_ep_open(DIR_IN, USB_XFER_CONTROL, USB_PACKET_SIZE);
}

void usb_event_setup(const uint8_t setup[8])
{
    struct usb_setup *s = &dev.setup;
    s->type = setup[0];
    s->request = setup[1];
    s->value = (uint16_t)(setup[2] | setup[3] << 8);
    s->index = (uint16_t)(setup[4] | setup[5] << 8);
    s->length = (uint16_t)(setup[6] | setup[7] << 8);
    dev.stage = IDLE; /* a new SETUP abandons whatever was going on */

    const uint8_t *data = dev.buf;
    uint16_t len = 0u;
    bool ok = false;
    if ((s->type & TYPE_MASK) == TYPE_STANDARD) {
        ok = standard_request(s, &data, &len);
    } else if ((s->type & TYPE_MASK) == TYPE_CLASS && dev.configuration != 0u) {
        ok = usb_class_setup(s, dev.buf, &len);
    }

    if (!ok) {
        stall();
    } else if (s->length == 0u) {
        send_status();
    } else if (s->type & DIR_IN) {
        dev.stage = DATA_IN;
        dev.next = data;
        dev.left = len < s->length ? len : s->length;
        dev.zlp = dev.left < s->length && dev.left % USB_PACKET_SIZE == 0u;
        /* The host may end the data early with its status packet. */
        usb_dcd_ep_receive(0u);
        send_chunk();
    } else if (s->length <= sizeof dev.buf) {
        dev.stage = DATA_OUT;
        dev.got = 0u;
        usb_dcd_ep_receive(0u);
    } else {
        stall();
    }
}

void usb_event_sent(uint8_t ep)
{
    if (ep != DIR_IN) {
        usb_class_sent(ep);
    } else if (dev.stage == DATA_IN) {
        if (dev.left != 0u || dev.zlp) {
            send_chunk();
        } else {
            dev.stage = STATUS_OUT;
        }
    } else if (dev.stage == STATUS_IN) {
        dev.stage = IDLE;
    }
}

void usb_event_received(uint8_t ep, const uint8_t *data, uint16_t len)
{
    if (ep != 0u) {
        usb_class_received(ep, data, len);
        return;
    }
    if (dev.stage != DATA_OUT) {
        dev.stage = IDLE; /* the status packet of a transfer to the host */
        return;
    }
    if (len > dev.setup.length - dev.got) {
        stall();
        return;
    }
    if (len != 0u) {
        __builtin_memcpy(dev.buf + dev.got, data, len);
        dev.got += len;
    }
    if (dev.got == dev.setup.length) {
        if (usb_class_data(&dev.setup, dev.buf, dev.got)) {
            send_status();
        } else {
            stall();
        }
    } else if (len == USB_PACKET_SIZE) {
        usb_dcd_ep_receive(0u);
    } else {
        stall(); /* less than announced */
    }
}

void usb_event_suspend(bool suspended)
{
    dev.suspended = suspended;
    if (!suspended && dev.configuration != 0u) {
        usb_class_resume();
    }
}
