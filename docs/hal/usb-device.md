# Writing a USB device

`usb.h` lets you make the board any USB device: a mouse, a keyboard, a
microphone, a network adapter, something of your own. You write two things:

1. **Descriptors**: byte arrays that tell the computer what the device is and
   which endpoints it has.
2. **Callbacks**: what to do when something happens. Only the ones you need.

The HAL does the rest: enumeration, the standard requests, opening the
endpoints your descriptors declare, splitting transfers into packets.

If all you want is a serial port, that is already written:
[USB serial port](usb.md). If terms like *endpoint* or *descriptor* are new,
read [How USB works](usb-protocol.md) first.

> Tested on the L552 against Linux's own drivers, with one device that is a
> keyboard and a microphone at once (`tests/usb_composite.c`): class requests,
> interrupt and isochronous IN, alternate settings. Isochronous OUT and remote
> wake-up have not run on hardware, nor has anything on the G564 or the F401.

## A mouse

A complete program for the L552 or the G564: hold the user button and the
pointer on your computer moves. No driver or program is needed on the computer.
Paste it over `app/nonsecure/main.c`, build and flash as usual, and connect the
user USB port.

```c
#include "clock.h"
#include "fw_time.h"
#include "gpio.h"
#include "usb.h"

#define EP_MOUSE 0x81u /* endpoint 1, device to host */

/* HID's own description of the data: 3 buttons, then X and Y as signed bytes. */
static const uint8_t report_descriptor[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01,
    0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x02, 0x81, 0x06, 0xC0, 0xC0,
};

/* What the device is. */
static const uint8_t device_descriptor[] = {
    /*              class, subclass, protocol, VID, PID, release, strings, configurations */
    USB_DEVICE_DESC(0, 0, 0, 0x1209, 0x0003, 0x0100, 1, 2, 0, 1),
};

/* What it consists of: one interface of class 3 (HID), with one endpoint. */
static const uint8_t configuration[] = {
    USB_CONFIG_DESC(34, 1, 1, 100),           /* 34 bytes, 1 interface, 100 mA */
    USB_INTERFACE_DESC(0, 0, 1, 3, 0, 0),     /* interface 0, 1 endpoint, HID */
    9, 0x21, USB_LE16(0x0111), 0, 1, 0x22, USB_LE16(sizeof report_descriptor),
    USB_ENDPOINT_DESC(EP_MOUSE, USB_XFER_INTERRUPT, 4, 10), /* 4 bytes, every 10 ms */
};
_Static_assert(sizeof configuration == 34, "update the length in USB_CONFIG_DESC");

/* Every control request passes through here first. */
static enum usb_answer control(struct usb_request *r)
{
    /* "Interface 0, what does your data look like?" */
    if (r->type == (USB_REQ_IN | USB_REQ_INTERFACE) && r->request == USB_GET_DESCRIPTOR &&
        r->value >> 8 == 0x22) {
        r->data = (void *)report_descriptor;
        r->len = sizeof report_descriptor;
        return USB_ACCEPT;
    }
    /* SET_IDLE, a HID request with nothing to do here. */
    if (r->type == (USB_REQ_CLASS | USB_REQ_INTERFACE) && r->request == 0x0A) {
        return USB_ACCEPT;
    }
    return USB_DEFAULT; /* everything else: the HAL knows */
}

static const uint8_t *const configurations[] = {configuration};
static const char *const strings[] = {"stm32-fw", "my mouse"}; /* strings 1 and 2 */

static const struct usb_device mouse = {
    .device = device_descriptor,
    .configs = configurations,
    .strings = strings,
    .string_count = 2,
    .control = control,
};

int main(void)
{
    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init(); /* with TrustZone the secure image already did this */
#endif
    pins_init();
    time_init();           /* before usb_init */
    gpio_config(PIN_BUTTON, GPIO_IN, GPIO_PP, GPIO_PULL_DOWN, GPIO_SPEED_LOW, 0);
    __enable_irq();
    usb_init(&mouse, 2u);  /* 2 is the interrupt priority */

    static uint8_t report[3]; /* buttons, dx, dy; static: it is sent after we return */
    for (;;) {
        if (pin_read(PIN_BUTTON) && usb_configured() && !usb_busy(EP_MOUSE)) {
            report[1] = 3;
            report[2] = 3;
            usb_write(EP_MOUSE, report, sizeof report);
        }
    }
}
```

## A device of your own

For a device that speaks your own protocol to your own program. This one sends
back, in upper case, whatever the computer sends it. The pattern is the usual
one: start a read, and when it completes, start a write; when that completes,
read again.

```c
#include "clock.h"
#include "fw_time.h"
#include "gpio.h"
#include "usb.h"

#define EP_OUT 0x01u /* computer to board */
#define EP_IN  0x81u /* board to computer */

static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESC(0, 0, 0, 0x1209, 0x0004, 0x0100, 0, 0, 0, 1),
};
static const uint8_t configuration[] = {
    USB_CONFIG_DESC(32, 1, 1, 100),
    USB_INTERFACE_DESC(0, 0, 2, 0xFF, 0, 0), /* class 0xFF: vendor specific */
    USB_ENDPOINT_DESC(EP_OUT, USB_XFER_BULK, 64, 0),
    USB_ENDPOINT_DESC(EP_IN, USB_XFER_BULK, 64, 0),
};
static const uint8_t *const configurations[] = {configuration};

static uint8_t buf[64];

static void configured(uint8_t value)
{
    if (value != 0) { /* 0 means unplugged or reset */
        usb_read(EP_OUT, buf, sizeof buf);
    }
}

static void received(uint8_t ep, size_t len)
{
    (void)ep;
    for (size_t i = 0; i < len; i++) {
        if (buf[i] >= 'a' && buf[i] <= 'z') {
            buf[i] -= 'a' - 'A';
        }
    }
    usb_write(EP_IN, buf, len);
}

static void sent(uint8_t ep)
{
    (void)ep;
    usb_read(EP_OUT, buf, sizeof buf);
}

static const struct usb_device device = {
    .device = device_descriptor,
    .configs = configurations,
    .configured = configured,
    .received = received,
    .sent = sent,
};

int main(void)
{
    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
    pins_init();
    time_init();
    __enable_irq();
    usb_init(&device, 2u);
    for (;;) {
        __WFI(); /* it all happens in the callbacks */
    }
}
```

On the computer, with [pyusb](https://pypi.org/project/pyusb/) (on Linux, as root
or with a udev rule for the device):

```python
import usb.core

dev = usb.core.find(idVendor=0x1209, idProduct=0x0004)
dev.set_configuration()
dev.write(0x01, b"hello")
print(bytes(dev.read(0x81, 64)))  # b'HELLO'
```

## How do I...

| I want to | Do |
|---|---|
| Send data to the computer | `usb_write(0x81, data, len)`; `sent` is called when it has gone |
| Receive data | `usb_read(0x01, buf, size)`; `received` is called when it is there |
| Know when I may start | `configured` is called with a value other than 0, or poll `usb_configured()` |
| Answer a class request (HID, CDC, DFU, ...) | In `control`, check `r->type & USB_REQ_TYPE` for `USB_REQ_CLASS` |
| Answer a vendor request | The same, with `USB_REQ_VENDOR` |
| Send data in answer to a request | Set `r->data` and `r->len`, return `USB_ACCEPT` |
| Receive the data of a request | At the first call point `r->data` at a buffer and set `r->len` to its size; you are called again with `r->received` true |
| Take my time over a request (erase flash, ...) | Return `USB_LATER`, call `usb_control_finish()` from main when done |
| Refuse a request | Return `USB_STALL` |
| Serve another descriptor (HID report, BOS, MS OS, a Unicode string) | Answer its `USB_GET_DESCRIPTOR` in `control` |
| Change how a standard request is handled | Answer it in `control`: you see it before the HAL does |
| Have alternate settings (audio, video, CDC-ECM) | Put them in the configuration descriptor; `alt_setting` is called when the host switches |
| Use isochronous endpoints | `USB_XFER_ISOCHRONOUS` in the endpoint descriptor. One `usb_write` of up to one packet goes out per frame; a `usb_read` completes after one packet |
| Do something every millisecond, in step with the host | Set `frame`; `usb_frame()` is the frame number |
| Combine devices (keyboard + microphone, ...) | Put all their interfaces in one configuration. `r->index` says which interface a request is for. See `tests/usb_composite.c` |
| Offer several configurations | List them in `configs`, and say how many in the device descriptor |
| Stall an endpoint (mass storage does) | `usb_halt(ep, true)`; the host ends it, or `usb_halt(ep, false)` |
| Wake a sleeping computer | Set bit 5 of the configuration's `bmAttributes`, call `usb_wakeup()` |
| Re-enumerate as something else (DFU) | `usb_connect(false)`, wait, `usb_connect(true)` |

## Rules

- **Callbacks run in the USB interrupt.** Keep them short. For slow work set a
  flag for main, or use `USB_LATER`.
- **Buffers must stay valid** until the transfer is over: `static`, not a local
  of a function that returns.
- **One transfer per endpoint at a time.** `usb_write` and `usb_read` return
  false while the last one is still going.
- **A reset ends everything.** After `configured` is called, start your reads
  again. A suspend or a halt does not: those transfers continue afterwards.
- **No empty packet is added for you.** If a transfer is an exact multiple of
  the packet size and your protocol needs the host to see that it ended, send
  one: `usb_write(ep, NULL, 0)`.
- **The device descriptor's `bMaxPacketSize0` is 64**, which `USB_DEVICE_DESC`
  fills in.
- **Get your own VID and PID** before you hand a device to anyone. 0x1209 with
  a low PID is [pid.codes](https://pid.codes)' range for testing.

## What the chip can do

The API is the same everywhere. How much fits depends on the controller, and a
configuration that does not fit is refused when the host selects it.

| | L552 | G564 | F401 |
|---|---|---|---|
| Endpoint numbers besides 0 | 1 to 7 | 1 to 7 | 1 to 3 |
| Limit on endpoints | 7 registers: an IN and an OUT of the same number and type share one, an isochronous endpoint takes one alone | the same | one IN and one OUT per number |
| Buffer memory for them | 832 bytes; isochronous endpoints count twice | 1856 bytes; the same | 704 bytes for all IN endpoints, at least 64 each; OUT packets up to 384 bytes |

Each endpoint counts with the largest packet any of its alternate settings gives
it. Endpoint numbers above 7 are not supported on any chip.

This is a full-speed device stack: no high speed, and no USB host (plugging a
keyboard *into* the board).

## Reference

Everything is declared, with comments, in `include/usb.h`.

| | |
|---|---|
| `usb_init(&device, priority)` | Start; needs `time_init()` first |
| `bool usb_write(ep, data, len)` | Start sending; false if it could not start |
| `bool usb_read(ep, buf, size)` | Start receiving; false if it could not start |
| `bool usb_busy(ep)` | A transfer is running |
| `void usb_cancel(ep)` | Drop the running transfer |
| `void usb_halt(ep, halt)`, `bool usb_halted(ep)` | Stall an endpoint, or end that |
| `bool usb_configured(void)` | A host has set the device up, and the bus is awake |
| `uint8_t usb_alt(interface)` | The alternate setting the host selected |
| `uint16_t usb_frame(void)` | Frame number; counts while `frame` is set |
| `void usb_control_finish(ok, data, len)` | End a request answered with `USB_LATER` |
| `bool usb_wakeup(void)` | Wake the host, if it allowed that |
| `void usb_connect(on)` | Leave or join the bus |

`CFG_USB_MAX_INTERFACES` in `config.h` is 8 by default.

## Useful macros

| Macro | Gives |
|---|---|
| `USB_DEVICE_DESC(...)` | The 18 bytes of a device descriptor |
| `USB_CONFIG_DESC(total, interfaces, value, mA)` | The head of a bus-powered configuration |
| `USB_INTERFACE_DESC(number, alt, endpoints, class, subclass, protocol)` | An interface descriptor |
| `USB_ENDPOINT_DESC(address, type, packet, interval)` | An endpoint descriptor |
| `USB_LE16(x)` | A 16-bit field as two bytes |
| `FW_USB_VERSION` | The chip's controller driver; 0 when there is none |
| `CHIP_USB_CLOCK_OK` | Whether the chosen clocks allow USB |
