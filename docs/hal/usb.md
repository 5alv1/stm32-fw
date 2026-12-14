# USB serial port

`usb_serial.h` makes the board a serial port over its own USB connector
(CDC-ACM). The host needs no driver: on Linux it is `/dev/ttyACM*`.

> No chip has a controller driver yet, so `usb_serial_init` stops the build.
> Enumeration and the serial port are written and tested on the PC only.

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
| `drivers/usb_core.c` | Enumeration and control transfers |
| `drivers/usb_<ip>.c` | The controller: implements `include/usb_dcd.h` |

A controller driver implements the `usb_dcd_*` functions, reports the
`usb_event_*` events from its interrupt and is added to the chip's
`DRIVER_SRCS`. `chip.h` then sets `FW_USB_VERSION`. With TrustZone its
`usb_dcd_init` needs the interrupt check (`include/tz_irq.h`).
`tests/host/test_usb.c` is a fake controller and host, and shows the calls in
order.

## Useful macros

| Macro | Gives |
|---|---|
| `USB_PACKET_SIZE` | Largest packet of a full-speed control or bulk endpoint |
| `FW_USB_VERSION` | The chip's controller driver; 0 when there is none |
