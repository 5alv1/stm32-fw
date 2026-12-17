/* usb_core.c - the device side of USB above the controller: enumeration,
 * control transfers, and transfers on the endpoints the descriptors declare
 * (usb.h). No registers: a controller driver is underneath (usb_dcd.h). */

#include "usb_dcd.h"

#ifndef CFG_USB_MAX_INTERFACES
#define CFG_USB_MAX_INTERFACES 8u
#endif

#define FEATURE_ENDPOINT_HALT 0u
#define FEATURE_REMOTE_WAKEUP 1u
#define ATTR_SELF_POWERED     0x40u /* bmAttributes of a configuration */
#define ATTR_REMOTE_WAKEUP    0x20u

enum stage { IDLE, DATA_IN, DATA_OUT, STATUS_IN, STATUS_OUT, WAIT_IN, WAIT_STATUS };

struct endpoint {
    uint8_t *data;     /* where the next packet comes from or goes */
    size_t left;       /* bytes of the transfer not yet done */
    size_t done;       /* bytes received */
    uint16_t size;     /* packet size; 0: the endpoint is not open */
    uint16_t packet;   /* bytes (IN) or room (OUT) of the packet in hand */
    uint8_t type;
    volatile bool busy;
    bool halted;
};

static struct {
    const struct usb_device *device;
    const uint8_t *config; /* the selected configuration's descriptors, or NULL */
    struct endpoint ep[2][USB_EP_NUMBERS];
    uint8_t alt[CFG_USB_MAX_INTERFACES];
    bool suspended;
    bool wakeup_allowed;
    volatile uint16_t frame;
    /* endpoint 0 */
    struct usb_request request;
    enum stage stage;
    uint8_t *next;  /* data still to send, or where the next packet goes */
    uint16_t left, got;
    bool zlp;       /* end the data with an empty packet */
    uint8_t buf[USB_EP0_SIZE];
    uint8_t spill[USB_EP0_SIZE]; /* a packet for which there is no other place */
} dev;

static uint32_t lock(void)
{
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    return masked;
}

static void unlock(uint32_t masked)
{
    if (!masked) {
        __enable_irq();
    }
}

static struct endpoint *endpoint(uint32_t ep)
{
    if ((ep & ~0x80u) == 0u || (ep & ~0x80u) >= USB_EP_NUMBERS) {
        return NULL;
    }
    struct endpoint *e = &dev.ep[ep >> 7][ep & 0x0Fu];
    return e->size ? e : NULL;
}

bool usb_configured(void)
{
    return dev.config != NULL && !dev.suspended;
}

uint8_t usb_alt(uint8_t interface)
{
    return interface < CFG_USB_MAX_INTERFACES ? dev.alt[interface] : 0u;
}

uint16_t usb_frame(void)
{
    return dev.frame;
}

/* ------------------------------------------------------- descriptor walks -- */

static uint32_t total_length(const uint8_t *config)
{
    return config[2] | (uint32_t)config[3] << 8;
}

/* The descriptor after `d` in `config`, the first one for d == config; NULL at
 * the end, or at a length that cannot be right. */
static const uint8_t *next_descriptor(const uint8_t *config, const uint8_t *d)
{
    const uint8_t *end = config + total_length(config);
    if (d[0] < 2u) {
        return NULL;
    }
    d += d[0];
    return d + 2 <= end && d + d[0] <= end ? d : NULL;
}

#define FOR_EACH_DESCRIPTOR(d, config) \
    for (const uint8_t *d = (config); d; d = next_descriptor((config), d))

static uint16_t packet_size(const uint8_t *d)
{
    return (uint16_t)((d[4] | d[5] << 8) & 0x7FFu);
}

static bool has_interface(uint16_t interface, uint16_t alt)
{
    if (!dev.config || interface >= CFG_USB_MAX_INTERFACES) {
        return false;
    }
    FOR_EACH_DESCRIPTOR(d, dev.config) {
        if (d[1] == USB_DESC_INTERFACE && d[0] >= 9u && d[2] == interface && d[3] == alt) {
            return true;
        }
    }
    return false;
}

/* Opens or closes the endpoints of one setting of one interface. */
static void set_endpoints(uint8_t interface, uint8_t alt, bool open)
{
    bool ours = false;
    FOR_EACH_DESCRIPTOR(d, dev.config) {
        if (d[1] == USB_DESC_INTERFACE && d[0] >= 9u) {
            ours = d[2] == interface && d[3] == alt;
        } else if (ours && d[1] == USB_DESC_ENDPOINT && d[0] >= 7u) {
            uint8_t address = d[2];
            struct endpoint *e = &dev.ep[address >> 7][address & 0x07u];
            if (open) {
                *e = (struct endpoint){.size = packet_size(d), .type = d[3] & 3u};
                usb_dcd_ep_open(address, (enum usb_ep_type)e->type, e->size);
            } else {
                *e = (struct endpoint){0};
                usb_dcd_ep_close(address);
            }
        }
    }
}

/* Buffer space for every endpoint of `config`, sized for its largest setting. */
static bool reserve(const uint8_t *config)
{
    uint16_t size[2][USB_EP_NUMBERS] = {{0}};
    uint8_t type[2][USB_EP_NUMBERS] = {{0}};
    FOR_EACH_DESCRIPTOR(d, config) {
        if (d[1] == USB_DESC_ENDPOINT && d[0] >= 7u) {
            uint32_t n = d[2] & 0x7Fu, in = d[2] >> 7;
            if (n == 0u || n >= USB_EP_NUMBERS || packet_size(d) == 0u) {
                return false;
            }
            if (packet_size(d) > size[in][n]) {
                size[in][n] = packet_size(d);
            }
            type[in][n] = d[3] & 3u;
        }
    }
    for (uint32_t in = 0; in < 2u; in++) {
        for (uint32_t n = 1; n < USB_EP_NUMBERS; n++) {
            if (size[in][n] &&
                !usb_dcd_ep_alloc((uint8_t)(n | in << 7), (enum usb_ep_type)type[in][n], size[in][n])) {
                usb_dcd_ep_close_all();
                return false;
            }
        }
    }
    return true;
}

static void deconfigure(void)
{
    bool was = dev.config != NULL;
    usb_dcd_ep_close_all();
    dev.config = NULL;
    __builtin_memset(dev.ep, 0, sizeof dev.ep);
    __builtin_memset(dev.alt, 0, sizeof dev.alt);
    if (was && dev.device->configured) {
        dev.device->configured(0u);
    }
}

static bool select_configuration(uint16_t value)
{
    const uint8_t *config = NULL;
    for (uint32_t i = 0; value != 0u && i < dev.device->device[17]; i++) {
        if (dev.device->configs[i][5] == value) {
            config = dev.device->configs[i];
            break;
        }
    }
    if (value != 0u && !config) {
        return false;
    }
    deconfigure();
    if (!config) {
        return true;
    }
    if (config[4] > CFG_USB_MAX_INTERFACES || !reserve(config)) {
        return false;
    }
    dev.config = config;
    for (uint8_t i = 0; i < config[4]; i++) {
        set_endpoints(i, 0u, true);
    }
    if (dev.device->configured) {
        dev.device->configured((uint8_t)value);
    }
    return true;
}

/* -------------------------------------------------- transfers on endpoints -- */

/* Hands the controller the packet in hand. */
static void issue(uint8_t address, struct endpoint *e)
{
    if (address & 0x80u) {
        usb_dcd_ep_send(address, e->data, e->packet);
    } else {
        usb_dcd_ep_receive(address, e->packet ? e->data : dev.spill, e->packet);
    }
}

static void next_packet(uint8_t address, struct endpoint *e)
{
    e->packet = e->left < e->size ? (uint16_t)e->left : e->size;
    if (!e->halted) {
        issue(address, e);
    }
}

static bool start(uint8_t address, const void *data, size_t len)
{
    uint32_t masked = lock();
    struct endpoint *e = endpoint(address);
    bool ok = e && usb_configured() && !e->busy;
    if (ok) {
        e->data = (uint8_t *)(uintptr_t)data;
        e->left = len;
        e->done = 0u;
        e->busy = true;
        next_packet(address, e);
    }
    unlock(masked);
    return ok;
}

bool usb_write(uint8_t ep, const void *data, size_t len)
{
    return (ep & 0x80u) && start(ep, data, len);
}

bool usb_read(uint8_t ep, void *buf, size_t size)
{
    return !(ep & 0x80u) && start(ep, buf, size);
}

bool usb_busy(uint8_t ep)
{
    struct endpoint *e = endpoint(ep);
    return e && e->busy;
}

void usb_cancel(uint8_t ep)
{
    uint32_t masked = lock();
    struct endpoint *e = endpoint(ep);
    if (e && e->busy) {
        e->busy = false;
        if (!e->halted) {
            /* Closing and opening would reset the data toggle on one side only. */
            usb_dcd_ep_close(ep);
            usb_dcd_ep_open(ep, (enum usb_ep_type)e->type, e->size);
        }
    }
    unlock(masked);
}

/* Back to the default state: not halted, data toggle DATA0. A transfer that was
 * running goes on, with the packet the controller has just dropped. */
static void endpoint_reset(uint8_t address, struct endpoint *e)
{
    e->halted = false;
    usb_dcd_ep_stall(address, false);
    if (e->busy) {
        issue(address, e);
    }
}

void usb_halt(uint8_t ep, bool halt)
{
    uint32_t masked = lock();
    struct endpoint *e = endpoint(ep);
    if (e && halt) {
        e->halted = true;
        usb_dcd_ep_stall(ep, true);
    } else if (e) {
        endpoint_reset(ep, e);
    }
    unlock(masked);
}

bool usb_halted(uint8_t ep)
{
    struct endpoint *e = endpoint(ep);
    return e && e->halted;
}

/* ------------------------------------------------------ standard requests -- */

/* String descriptor `index` in dev.buf; its length, or 0 if there is none. */
static uint16_t string_descriptor(uint8_t index)
{
    uint32_t n = 2u;
    if (index == 0u) {
        dev.buf[n++] = 0x09u; /* English (US) */
        dev.buf[n++] = 0x04u;
    } else if (index <= dev.device->string_count) {
        for (const char *s = dev.device->strings[index - 1u]; *s && n < sizeof dev.buf; s++) {
            dev.buf[n++] = (uint8_t)*s; /* ASCII to UTF-16 */
            dev.buf[n++] = 0u;
        }
    } else {
        return 0u;
    }
    dev.buf[0] = (uint8_t)n;
    dev.buf[1] = USB_DESC_STRING;
    return (uint16_t)n;
}

static bool get_descriptor(struct usb_request *r)
{
    uint8_t index = (uint8_t)r->value;
    const uint8_t *d;
    switch (r->value >> 8) {
    case USB_DESC_DEVICE:
        d = dev.device->device;
        r->len = d[0];
        break;
    case USB_DESC_CONFIGURATION:
        if (index >= dev.device->device[17]) {
            return false;
        }
        d = dev.device->configs[index];
        r->len = (uint16_t)total_length(d);
        break;
    case USB_DESC_STRING:
        r->len = string_descriptor(index);
        return r->len != 0u;
    default:
        return false;
    }
    r->data = (void *)(uintptr_t)d;
    return true;
}

static bool feature(const struct usb_request *r, bool set)
{
    uint8_t recipient = r->type & USB_REQ_RECIPIENT;
    if (recipient == USB_REQ_DEVICE && r->value == FEATURE_REMOTE_WAKEUP) {
        if (!dev.config || !(dev.config[7] & ATTR_REMOTE_WAKEUP)) {
            return false;
        }
        dev.wakeup_allowed = set;
        return true;
    }
    if (recipient != USB_REQ_ENDPOINT || r->value != FEATURE_ENDPOINT_HALT || r->index > 0xFFu) {
        return false;
    }
    if ((r->index & 0x7Fu) == 0u) {
        return true;
    }
    if (!endpoint(r->index)) {
        return false;
    }
    usb_halt((uint8_t)r->index, set);
    return true;
}

static bool set_interface(uint16_t interface, uint16_t alt)
{
    if (!has_interface(interface, alt)) {
        return false;
    }
    uint8_t number = (uint8_t)interface, old = dev.alt[number];
    if (old == alt) {
        /* The same endpoints, back in their default state (USB 2.0 9.1.1.5). */
        bool ours = false;
        FOR_EACH_DESCRIPTOR(d, dev.config) {
            if (d[1] == USB_DESC_INTERFACE && d[0] >= 9u) {
                ours = d[2] == number && d[3] == alt;
            } else if (ours && d[1] == USB_DESC_ENDPOINT && d[0] >= 7u) {
                struct endpoint *e = endpoint(d[2]);
                if (e) {
                    endpoint_reset(d[2], e);
                }
            }
        }
    } else {
        set_endpoints(number, old, false);
        dev.alt[number] = (uint8_t)alt;
        set_endpoints(number, (uint8_t)alt, true);
    }
    if (dev.device->alt_setting) {
        dev.device->alt_setting(number, (uint8_t)alt);
    }
    return true;
}

static bool standard_request(struct usb_request *r)
{
    uint8_t recipient = r->type & USB_REQ_RECIPIENT;
    bool in = r->type & USB_REQ_IN;

    switch (r->request) {
    case USB_GET_STATUS:
        if (!in) {
            return false;
        }
        dev.buf[0] = dev.buf[1] = 0u;
        r->len = 2u;
        if (recipient == USB_REQ_DEVICE) {
            if (dev.config) {
                dev.buf[0] = (uint8_t)((dev.config[7] & ATTR_SELF_POWERED ? 1u : 0u) |
                                       (dev.wakeup_allowed ? 2u : 0u));
            }
            return true;
        }
        if (recipient == USB_REQ_INTERFACE) {
            return dev.config != NULL && r->index < dev.config[4];
        }
        if (recipient != USB_REQ_ENDPOINT || r->index > 0xFFu) {
            return false;
        }
        if ((r->index & 0x7Fu) == 0u) {
            return true;
        }
        if (!endpoint(r->index)) {
            return false;
        }
        dev.buf[0] = usb_halted((uint8_t)r->index);
        return true;
    case USB_CLEAR_FEATURE:
    case USB_SET_FEATURE:
        return !in && r->length == 0u && feature(r, r->request == USB_SET_FEATURE);
    case USB_SET_ADDRESS:
        if (in || recipient != USB_REQ_DEVICE || r->length != 0u || r->value > 127u) {
            return false;
        }
        usb_dcd_set_address((uint8_t)r->value);
        return true;
    case USB_GET_DESCRIPTOR:
        return in && recipient == USB_REQ_DEVICE && get_descriptor(r);
    case USB_GET_CONFIGURATION:
        dev.buf[0] = dev.config ? dev.config[5] : 0u;
        r->len = 1u;
        return in && recipient == USB_REQ_DEVICE;
    case USB_SET_CONFIGURATION:
        return !in && recipient == USB_REQ_DEVICE && r->length == 0u &&
               select_configuration(r->value);
    case USB_GET_INTERFACE:
        if (!in || recipient != USB_REQ_INTERFACE || !dev.config || r->index >= dev.config[4]) {
            return false;
        }
        dev.buf[0] = dev.alt[r->index];
        r->len = 1u;
        return true;
    case USB_SET_INTERFACE:
        return !in && recipient == USB_REQ_INTERFACE && r->length == 0u &&
               set_interface(r->index, r->value);
    default:
        return false;
    }
}

/* ------------------------------------------------------ control transfers -- */

static void stall(void)
{
    dev.stage = IDLE;
    usb_dcd_ep_stall(0x80u, true);
    usb_dcd_ep_stall(0u, true);
}

static void send_status(void)
{
    dev.stage = STATUS_IN;
    usb_dcd_ep_send(0x80u, NULL, 0u);
}

static void send_chunk(void)
{
    uint16_t n = dev.left < USB_EP0_SIZE ? dev.left : (uint16_t)USB_EP0_SIZE;
    if (n < USB_EP0_SIZE) {
        dev.zlp = false; /* a short packet ends the data by itself */
    }
    usb_dcd_ep_send(0x80u, dev.next, n);
    dev.next += n;
    dev.left -= n;
}

static void send_data(const void *data, uint16_t len)
{
    uint16_t asked = dev.request.length;
    dev.stage = DATA_IN;
    dev.next = (uint8_t *)(uintptr_t)data;
    dev.left = len < asked ? len : asked;
    dev.zlp = dev.left < asked && dev.left % USB_EP0_SIZE == 0u;
    send_chunk();
}

static void receive_chunk(void)
{
    uint16_t room = (uint16_t)(dev.request.length - dev.got);
    usb_dcd_ep_receive(0u, dev.next + dev.got, room < USB_EP0_SIZE ? room : USB_EP0_SIZE);
}

static enum usb_answer ask(struct usb_request *r)
{
    return dev.device->control ? dev.device->control(r) : USB_DEFAULT;
}

void usb_event_setup(const uint8_t setup[8])
{
    struct usb_request *r = &dev.request;
    *r = (struct usb_request){
        .type = setup[0],
        .request = setup[1],
        .value = (uint16_t)(setup[2] | setup[3] << 8),
        .index = (uint16_t)(setup[4] | setup[5] << 8),
        .length = (uint16_t)(setup[6] | setup[7] << 8),
        .data = dev.buf,
    };
    bool in = r->type & USB_REQ_IN;
    r->len = in ? 0u : sizeof dev.buf;
    dev.stage = IDLE; /* a new SETUP abandons whatever was going on */

    enum usb_answer answer = ask(r);
    if (answer == USB_DEFAULT) {
        answer = (r->type & USB_REQ_TYPE) == USB_REQ_STANDARD && standard_request(r)
                     ? USB_ACCEPT
                     : USB_STALL;
    }
    bool data_out = !in && r->length != 0u;
    if (answer == USB_STALL || (data_out && (!r->data || r->len < r->length))) {
        stall();
    } else if (data_out) {
        /* USB_LATER counts for the second call, when the data is here. */
        dev.stage = DATA_OUT;
        dev.next = r->data;
        dev.got = 0u;
        receive_chunk();
    } else if (r->length == 0u) {
        if (answer == USB_LATER) {
            dev.stage = WAIT_STATUS;
        } else {
            send_status();
        }
    } else {
        /* The host may end the data early with its status packet. */
        usb_dcd_ep_receive(0u, dev.spill, sizeof dev.spill);
        if (answer == USB_LATER) {
            dev.stage = WAIT_IN;
        } else {
            send_data(r->data, r->len);
        }
    }
}

void usb_control_finish(bool ok, const void *data, uint16_t len)
{
    uint32_t masked = lock();
    if (dev.stage == WAIT_IN || dev.stage == WAIT_STATUS) {
        if (!ok) {
            stall();
        } else if (dev.stage == WAIT_IN) {
            send_data(data, len);
        } else {
            send_status();
        }
    }
    unlock(masked);
}

static void control_received(uint16_t len)
{
    if (dev.stage != DATA_OUT) {
        dev.stage = IDLE; /* the status packet of a transfer to the host */
        return;
    }
    uint16_t left = (uint16_t)(dev.request.length - dev.got);
    if (len > left) {
        stall();
        return;
    }
    dev.got += len;
    if (dev.got == dev.request.length) {
        struct usb_request *r = &dev.request;
        r->received = true;
        switch (ask(r)) {
        case USB_ACCEPT:
            send_status();
            break;
        case USB_LATER:
            dev.stage = WAIT_STATUS;
            break;
        default:
            stall();
        }
    } else if (len == USB_EP0_SIZE) {
        receive_chunk();
    } else {
        stall(); /* less than announced */
    }
}

/* -------------------------------------------- events from the controller -- */

void usb_event_reset(void)
{
    dev.stage = IDLE;
    dev.suspended = false;
    dev.wakeup_allowed = false;
    deconfigure();
    usb_dcd_ep_open(0u, USB_XFER_CONTROL, USB_EP0_SIZE);
    usb_dcd_ep_open(0x80u, USB_XFER_CONTROL, USB_EP0_SIZE);
}

void usb_event_sent(uint8_t ep)
{
    if (ep == 0x80u) {
        if (dev.stage == DATA_IN) {
            if (dev.left != 0u || dev.zlp) {
                send_chunk();
            } else {
                dev.stage = STATUS_OUT;
            }
        } else if (dev.stage == STATUS_IN) {
            dev.stage = IDLE;
        }
        return;
    }
    struct endpoint *e = endpoint(ep);
    if (!e || !e->busy || e->halted) {
        return;
    }
    e->data += e->packet;
    e->left -= e->packet;
    if (e->left != 0u) {
        next_packet(ep, e);
    } else {
        e->busy = false;
        if (dev.device->sent) {
            dev.device->sent(ep);
        }
    }
}

void usb_event_missed(uint8_t ep)
{
    struct endpoint *e = endpoint(ep);
    if (e && e->busy && !e->halted) {
        issue(ep, e);
    }
}

void usb_event_received(uint8_t ep, uint16_t len)
{
    if (ep == 0u) {
        control_received(len);
        return;
    }
    struct endpoint *e = endpoint(ep);
    if (!e || !e->busy || e->halted) {
        return;
    }
    uint16_t kept = len < e->packet ? len : e->packet;
    e->data += kept;
    e->left -= kept;
    e->done += kept;
    if (len == e->size && e->left != 0u && e->type != USB_XFER_ISOCHRONOUS) {
        next_packet(ep, e);
    } else {
        e->busy = false;
        if (dev.device->received) {
            dev.device->received(ep, e->done);
        }
    }
}

void usb_event_suspend(bool suspended)
{
    if (suspended == dev.suspended) {
        return;
    }
    dev.suspended = suspended;
    if (dev.device->suspended) {
        dev.device->suspended(suspended);
    }
}

void usb_event_frame(uint16_t frame)
{
    dev.frame = frame;
    if (dev.device->frame) {
        dev.device->frame();
    }
}

/* ---------------------------------------------------------- the device ---- */

void usb_setup_device(const struct usb_device *device, uint32_t priority)
{
    dev.device = device;
    usb_dcd_init(priority);
    usb_dcd_frames(device->frame != NULL);
}

void usb_connect(bool on)
{
    uint32_t masked = lock();
    if (!on) {
        /* No bus reset will say so. */
        dev.stage = IDLE;
        deconfigure();
    }
    usb_dcd_connect(on);
    unlock(masked);
}

bool usb_wakeup(void)
{
    if (!dev.suspended || !dev.wakeup_allowed || !dev.config) {
        return false;
    }
    usb_dcd_wakeup(true);
    uint32_t start_ms = millis(); /* 1 to 15 ms of resume signalling */
    while (millis() - start_ms < 3u) {
    }
    usb_dcd_wakeup(false);
    /* The controller does not report a resume it drove itself. */
    uint32_t masked = lock();
    usb_event_suspend(false);
    unlock(masked);
    return true;
}
