/* usb_composite.c - hardware test of usb.h, and an example of it: one device
 * that is a keyboard (it never presses a key) and a microphone (a 1 kHz tone).
 * Between them they use class requests, a descriptor asked of an interface, an
 * interrupt endpoint, alternate settings and an isochronous endpoint. The host
 * needs no driver; the console reports what it does.
 *
 *   make BOARD=nucleo_l552ze_q TZ=1 APP_SRCS=tests/usb_composite.c */
#include "clock.h"
#include "console.h"
#include "fw_time.h"
#include "gpio.h"
#include "usb.h"

#define KEYBOARD     0u    /* interface numbers */
#define AUDIO        1u
#define MICROPHONE   2u
#define EP_KEYS      0x81u
#define EP_AUDIO     0x82u
#define SAMPLES      48u   /* per 1 ms frame: 48 kHz, mono, 16 bit */

/* HID class */
#define DESC_HID         0x21u
#define DESC_REPORT      0x22u
#define HID_SET_REPORT   0x09u
#define HID_SET_IDLE     0x0Au
#define HID_SET_PROTOCOL 0x0Bu

/* The standard boot keyboard: 8-byte reports in, one byte of LEDs out. */
static const uint8_t report_descriptor[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,                               /* keyboard */
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02,                               /* modifiers */
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,                               /* reserved */
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, /* LEDs */
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
    0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,                   /* six keys */
    0xC0,
};

static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESC(0u, 0u, 0u, 0x1209u, 0x0002u, 0x0100u, 1u, 2u, 0u, 1u),
};

#define HID_DESCRIPTOR 9u, DESC_HID, USB_LE16(0x0111u), 0u, 1u, DESC_REPORT, \
                       USB_LE16(sizeof report_descriptor)

static const uint8_t hid_descriptor[] = {HID_DESCRIPTOR};

static const uint8_t configuration[] = {
    USB_CONFIG_DESC(125u, 3u, 1u, 100u),

    USB_INTERFACE_DESC(KEYBOARD, 0u, 1u, 3u, 1u, 1u),
    HID_DESCRIPTOR,
    USB_ENDPOINT_DESC(EP_KEYS, USB_XFER_INTERRUPT, 8u, 10u),

    USB_INTERFACE_DESC(AUDIO, 0u, 0u, 1u, 1u, 0u),
    9u, 0x24u, 1u, USB_LE16(0x0100u), USB_LE16(30u), 1u, MICROPHONE,
    12u, 0x24u, 2u, 1u, USB_LE16(0x0201u), 0u, 1u, USB_LE16(0u), 0u, 0u, /* microphone */
    9u, 0x24u, 3u, 2u, USB_LE16(0x0101u), 0u, 1u, 0u,                    /* to USB */

    /* Setting 0 has no endpoint: no bandwidth is used until someone records. */
    USB_INTERFACE_DESC(MICROPHONE, 0u, 0u, 1u, 2u, 0u),
    USB_INTERFACE_DESC(MICROPHONE, 1u, 1u, 1u, 2u, 0u),
    7u, 0x24u, 1u, 2u, 1u, USB_LE16(1u),                                  /* PCM */
    11u, 0x24u, 2u, 1u, 1u, 2u, 16u, 1u, 0x80u, 0xBBu, 0x00u,             /* 48000 Hz */
    9u, USB_DESC_ENDPOINT, EP_AUDIO, 0x05u, USB_LE16(SAMPLES * 2u), 1u, 0u, 0u,
    7u, 0x25u, 1u, 0u, 0u, 0u, 0u,
};
_Static_assert(sizeof configuration == 125u, "wTotalLength is out of date");

/* One period of a sine at 1 kHz. */
static const int16_t tone[SAMPLES] = {
    0,     1044,  2071,  3061,  4000,  4870,  5657,  6347,  6928,  7391,  7727,  7932,
    8000,  7932,  7727,  7391,  6928,  6347,  5657,  4870,  4000,  3061,  2071,  1044,
    0,     -1044, -2071, -3061, -4000, -4870, -5657, -6347, -6928, -7391, -7727, -7932,
    -8000, -7932, -7727, -7391, -6928, -6347, -5657, -4870, -4000, -3061, -2071, -1044,
};

static const uint8_t no_keys[8];
static volatile uint32_t reports, packets, switches, led_writes;

static enum usb_answer control(struct usb_request *r)
{
    if ((r->type & USB_REQ_RECIPIENT) != USB_REQ_INTERFACE || r->index != KEYBOARD) {
        return USB_DEFAULT;
    }
    if ((r->type & USB_REQ_TYPE) == USB_REQ_STANDARD && r->request == USB_GET_DESCRIPTOR) {
        if (r->value >> 8 == DESC_REPORT) {
            r->data = (void *)(uintptr_t)report_descriptor;
            r->len = sizeof report_descriptor;
            return USB_ACCEPT;
        }
        if (r->value >> 8 == DESC_HID) {
            r->data = (void *)(uintptr_t)hid_descriptor;
            r->len = sizeof hid_descriptor;
            return USB_ACCEPT;
        }
    }
    if ((r->type & USB_REQ_TYPE) == USB_REQ_CLASS) {
        switch (r->request) {
        case HID_SET_REPORT: /* the LEDs: one byte from the host */
            led_writes += r->received;
            return USB_ACCEPT;
        case HID_SET_IDLE:
        case HID_SET_PROTOCOL:
            return USB_ACCEPT;
        default:
            break;
        }
    }
    return USB_DEFAULT;
}

static void configured(uint8_t value)
{
    if (value != 0u) {
        usb_write(EP_KEYS, no_keys, sizeof no_keys);
    }
}

static void alt_setting(uint8_t interface, uint8_t alt)
{
    switches++;
    if (interface == MICROPHONE && alt == 1u) {
        usb_write(EP_AUDIO, tone, sizeof tone);
    }
}

static void sent(uint8_t ep)
{
    if (ep == EP_KEYS) {
        reports++;
        usb_write(EP_KEYS, no_keys, sizeof no_keys);
    } else if (ep == EP_AUDIO) {
        packets++;
        usb_write(EP_AUDIO, tone, sizeof tone);
    }
}

static const uint8_t *const configurations[] = {configuration};
static const char *const strings[] = {"stm32-fw", "keyboard + microphone test"};

static const struct usb_device device = {
    .device = device_descriptor,
    .configs = configurations,
    .strings = strings,
    .string_count = 2u,
    .control = control,
    .configured = configured,
    .alt_setting = alt_setting,
    .sent = sent,
};

static void show(const char *what, uint32_t value)
{
    console_puts(what);
    console_put_u32(value);
}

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
    console_puts("\n" BOARD_NAME ": USB keyboard + microphone\n");
    usb_init(&device, 2u);

    for (;;) {
        delay_ms(1000u);
        show("configured ", usb_configured());
        show("  key reports ", reports);
        show("  LED writes ", led_writes);
        show("  setting changes ", switches);
        show("  microphone alt ", usb_alt(MICROPHONE));
        show("  audio packets ", packets);
        console_puts("\n");
    }
}
