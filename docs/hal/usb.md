# USB serial port

`usb_serial.h` makes the board a serial port over its own USB connector
(CDC-ACM). The host needs no driver: on Linux it is `/dev/ttyACM*`.

For any other kind of device see [Writing a USB device](usb-device.md); this
serial port is itself written on that API. If USB is new to you, there is a
short explanation of the protocol in [How USB works](usb-protocol.md).

| Chip | Controller driver | Connector on the Nucleo | Needs |
|---|---|---|---|
| L552 | `drivers/usb_fs.c` | CN1, the user USB-C port | HCLK above 26 MHz (no USB in voltage range 2), APB1 at 10 MHz or more |
| G564 | `drivers/usb_fs.c` | the user USB port | APB2 at 10 MHz or more |
| F401 | `drivers/usb_otg.c` | none: wire D- to PA11, D+ to PA12 | `CFG_CLK_SRC=CLK_SRC_HSE`, 48 MHz on the PLL's Q |
| F030, G071 | none | | the chip has no USB |

> Tested on the L552 (TrustZone, gcc and clang, a Linux host). The G564's and
> the F401's have not run on hardware yet.

## Examples

Each C example is a complete program for the L552 or the G564. Paste it over
`app/nonsecure/main.c`, then:

```sh
./fw use nucleo_l552ze_q --tz
./fw build
./fw flash
```

Connect the board's user USB port (CN1 on the L552) to the computer, in addition
to the ST-LINK cable. On Linux a new port appears, usually `/dev/ttyACM0` or
`/dev/ttyACM1`; `ls /dev/serial/by-id/` shows which one is `stm32-fw`. Open it
with any serial program, for example `picocom /dev/ttyACM1`. The baud rate does
not matter.

### Print to the computer

Sends a line every second, while a program on the computer has the port open.

```c
#include "clock.h"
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
    time_init();        /* before usb_serial_init */
    __enable_irq();
    usb_serial_init(2u); /* 2 is the interrupt priority */

    for (;;) {
        if (usb_serial_connected()) {
            static const char msg[] = "hello over USB\r\n";
            usb_serial_write(msg, sizeof msg - 1u); /* without the final \0 */
        }
        delay_ms(1000u);
    }
}
```

There is nothing to poll or service: USB runs in its interrupt, also during the
`delay_ms`.

### Control the LED

Type `1` for on, `0` for off, `t` to toggle. `usb_serial_getc` never blocks, so
the loop is free to do other work.

```c
#include "clock.h"
#include "fw_time.h"
#include "gpio.h"
#include "usb_serial.h"

static void say(const char *text)
{
    size_t len = 0;
    while (text[len]) {
        len++;
    }
    usb_serial_write(text, len);
}

int main(void)
{
    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
    pins_init();
    time_init();
    gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
    __enable_irq();
    usb_serial_init(2u);

    for (;;) {
        switch (usb_serial_getc()) {
        case -1: /* nothing was typed */
            break;
        case '1':
            pin_write(PIN_LED, true);
            say("on\r\n");
            break;
        case '0':
            pin_write(PIN_LED, false);
            say("off\r\n");
            break;
        case 't':
            pin_toggle(PIN_LED);
            say("toggled\r\n");
            break;
        default:
            say("type 1, 0 or t\r\n");
            break;
        }
    }
}
```

### Read a whole line

USB delivers bytes, not lines: collect them until Enter. This one echoes what
you type (a terminal does not) and answers when the line is complete.

```c
#include "clock.h"
#include "fw_time.h"
#include "gpio.h"
#include "usb_serial.h"

/* True once `line` holds a finished line. Call it as often as you like. */
static bool read_line(char *line, size_t size)
{
    static size_t len;
    int c;
    while ((c = usb_serial_getc()) >= 0) {
        if (c == '\r' || c == '\n') {
            if (len == 0u) {
                continue; /* the \n of a \r\n, or an empty line */
            }
            line[len] = '\0';
            len = 0;
            usb_serial_write("\r\n", 2u);
            return true;
        }
        if (len + 1u < size) { /* what does not fit is dropped */
            char ch = (char)c;
            line[len++] = ch;
            usb_serial_write(&ch, 1u);
        }
    }
    return false;
}

int main(void)
{
    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
    pins_init();
    time_init();
    __enable_irq();
    usb_serial_init(2u);

    char line[64];
    for (;;) {
        if (read_line(line, sizeof line)) {
            size_t len = 0;
            while (line[len]) {
                len++;
            }
            usb_serial_write("you said: ", 10u);
            usb_serial_write(line, len);
            usb_serial_write("\r\n", 2u);
        }
    }
}
```

### Talk to it from Python

With the LED example on the board and [pyserial](https://pypi.org/project/pyserial/)
on the computer:

```python
import serial

with serial.Serial("/dev/ttyACM1", timeout=1) as port:
    port.write(b"1")
    print(port.readline())  # b'on\r\n'
    port.write(b"0")
    print(port.readline())  # b'off\r\n'
```

### Handling errors

`write`, `read` and `flush` return an `enum fw_status`. The examples above
ignore it to stay short.

| Result | Means | Usually |
|---|---|---|
| `FW_OK` | Done (for `write`: queued) | |
| `FW_ERR_NO_HOST` | No cable, or the computer has not set the device up | Drop the data, try again later |
| `FW_ERR_TIMEOUT` | `write`, `flush`: the computer stopped reading. `read`: not enough bytes arrived | Retry, or give up on this message |

For example, counting what could not be sent:

```c
if (usb_serial_write(sample, sizeof sample) != FW_OK) {
    dropped++;
}
```

## Details

**L552, voltage range 1.** ST's errata ES0448 2.18.4 says the USB device may
malfunction (timing violations) in voltage range 1, and the workaround is to
use range 0 (above 80 MHz here) whenever USB is used. It is listed for chip
revision A only (DBGMCU_IDCODE REV_ID 0x1000; B is 0x2000). `CHIP_USB_CLOCK_OK`
still accepts range 1 (any HCLK from 26 to 80 MHz). The L552 on the owner's desk
reads DBGMCU_IDCODE 0x20016472, REV_ID 0x2001: not revision A, so the erratum
does not apply to it. On any other board read the revision
(`DBGMCU->IDCODE >> 16`) and try both ranges if it is A.

**After `pwr_stop()`.** On the L552 and G564 USB is clocked from HSI48, which
Stop switches off: until it is on again the device does not answer the host.
Call `chip_usb_enable()` when `pwr_stop` returns. It starts HSI48 again and
leaves the controller's registers, which Stop keeps, alone; do not call
`usb_serial_init` a second time for this, as that resets the controller while
the host still knows the device under its old address. A host that gave up on
the device meanwhile has to reset the port (or the cable be replugged). From
the reference manuals; not run on hardware.

The pins are in `BOARD_PINS`. With TrustZone the L552 and G564 boards hand the
USB interrupt to the non-secure image (`BOARD_TZ_NS_IRQS`), so the USB device
belongs to the application there. `tests/usb_echo.c` is a test program:

```sh
make BOARD=nucleo_l552ze_q TZ=1 APP_SRCS=tests/usb_echo.c
```

| Function | Does |
|---|---|
| `usb_serial_init(priority)` | Starts the USB device; needs `time_init()` first |
| `bool usb_serial_connected(void)` | A host has set the device up and a program has the port open |
| `enum fw_status usb_serial_write(const void *data, size_t len)` | Queues all of `data` |
| `enum fw_status usb_serial_flush(void)` | Waits until the host has taken everything |
| `enum fw_status usb_serial_read(void *data, size_t len)` | Fills the whole buffer |
| `int usb_serial_getc(void)` | Next received byte, or -1 if none; never blocks |

```c
usb_serial_init(2u);
for (;;) {
    int c = usb_serial_getc();
    if (c >= 0) {
        char echo = (char)c;
        usb_serial_write(&echo, 1u);
    }
}
```

Received data is never dropped: while the buffer has no room for a packet, the
host is made to wait. `write` returns `FW_ERR_NO_HOST` when no host has set the
device up (or the bus is suspended), and `FW_ERR_TIMEOUT` when the host stops
reading for `CFG_IO_TIMEOUT_MS`. It does not need `usb_serial_connected()`:
some programs open the port without raising DTR. Data queued when the cable is
pulled is dropped.

If the host halts an endpoint, nothing is sent or received on it until the halt
ends (or the host selects the interface again): what `write` queued waits in the
buffer, and `write` and `flush` time out if that takes too long. A packet that
was already on its way when the halt came is lost.

Read from one place only, and do not write from an interrupt that the USB
interrupt cannot preempt. The baud rate the host picks means nothing here.

## Settings (`config.h`)

| Macro | Default | |
|---|---|---|
| `CFG_USB_SERIAL_RX_BUF` | 256 | Bytes; a power of two, at least 64 |
| `CFG_USB_SERIAL_TX_BUF` | 256 | Bytes; a power of two |
| `CFG_USB_VID`, `CFG_USB_PID` | 0x1209, 0x0001 | pid.codes' test IDs: for your own bench only |
| `CFG_USB_MANUFACTURER`, `CFG_USB_PRODUCT` | `stm32-fw`, ... | At most 31 characters |

## Porting to a controller

Three layers, and only the lowest knows the chip:

| File | Holds |
|---|---|
| `drivers/usb_serial.c` | The serial port class and its buffers |
| `drivers/usb_core.c` | Enumeration, control transfers, transfers on endpoints: the API in `usb.h` |
| `drivers/usb_<ip>.c` | The controller: implements `include/usb_dcd.h` |

A controller driver implements the `usb_dcd_*` functions, reports the
`usb_event_*` events from its interrupt and is added to the chip's
`DRIVER_SRCS`. `chip.h` then sets `FW_USB_VERSION`, `CHIP_USB_IRQN`,
`CHIP_USB_ISR`, `CHIP_USB_CLOCK_OK` and `chip_usb_enable()`. The layers above
never send or receive on a stalled endpoint, so a driver need not guard that.

The G5's peripheral reports a received packet before it has finished writing it,
so `usb_fs.c` waits at least 1 us there for each one. The L5's does the same
(ES0448 2.18.3, which asks for 800 ns at full speed), so it waits as well.
`SET_ADDRESS` is always acted on after its status packet, address 0 included
(a device in the Address state going back to Default). The OTG driver stops an
armed OUT endpoint when endpoints are closed, through the global OUT NAK, as
ST's `USB_EPStopXfer` does; stalling or closing an IN endpoint discards its
transfer and its completion flag.
`tests/host/test_usb.c` is a fake controller and host, and shows the calls in
order.

## Useful macros

| Macro | Gives |
|---|---|
| `FW_USB_VERSION` | The chip's controller driver; 0 when there is none |
| `CHIP_USB_CLOCK_OK` | Whether the chosen clocks allow USB |
| `CHIP_USB_IRQN` | The USB interrupt, for `CFG_TZ_NS_IRQS` on a board of your own |
