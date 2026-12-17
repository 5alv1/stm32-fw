# How USB works

A short explanation of the USB protocol, as far as you need it to understand (or
debug) the serial port in this project. To just use it, read
[USB serial port](usb.md) instead; nothing here is required for that.

Everything below is about full-speed USB 2.0 (12 Mbit/s), which is what these
chips do, and uses this project's device as the running example.

## The host does all the talking

USB is not like a UART, where either side sends when it wants. The **host** (your
computer) starts every exchange, and the **device** (the board) only answers.

So a device that has data cannot send it. It puts the data in a buffer and waits
to be asked. The host asks all the time, usually many times a millisecond:

```text
host:   anything for me?          (IN)
device: no                        (NAK)
host:   anything for me?          (IN)
device: no                        (NAK)
host:   anything for me?          (IN)
device: yes: "hello"              (DATA)
host:   got it                    (ACK)
```

Directions are always named from the host's side. **IN** is device to host,
**OUT** is host to device. This trips up everyone at least once.

## Packets and transactions

One exchange is a *transaction*, and is made of up to three packets:

1. **Token**, from the host: who this is for, and which direction.
2. **Data**, from whichever side is sending.
3. **Handshake**, from whichever side received: how it went.

```text
OUT (host sends)                 IN (host asks)

host   ---- OUT  addr 5, ep 1 -> host   ---- IN   addr 5, ep 1 ->
host   ---- DATA0 "abc"      ->  device <--- DATA1 "xyz"       --
device <--- ACK              --  host   ---- ACK               ->
```

There are three handshakes worth knowing:

| Handshake | Means | What the host does |
|---|---|---|
| `ACK` | Received | Moves on |
| `NAK` | Not now: no data to give, or no room to take any | Tries again later |
| `STALL` | I won't: unknown request, or the endpoint is halted | Gives up and reports an error |

`NAK` is completely normal and is also how flow control works. When your program
stops calling `usb_serial_getc` and the receive buffer fills up, the device NAKs,
and the program on the computer simply blocks in its `write`. No data is lost.

## DATA0 and DATA1

Suppose the device receives a packet and answers `ACK`, but the ACK is corrupted
on the wire. The host thinks the packet was lost and sends it again. How does the
device know it is a repeat?

Data packets alternate between two labels, `DATA0` and `DATA1`, separately for
each endpoint. A packet with the same label as the previous one is a repeat: ACK
it and throw it away. This one bit is called the **data toggle**. The controller
hardware handles it; the driver only has to reset it at the right moments (when
an endpoint is opened or a halt is cleared).

## Endpoints

A device has several independent mailboxes, called **endpoints**. Each has a
number and a direction, written together as one byte: the top bit is set for IN.
So `0x01` is endpoint 1 OUT and `0x81` is endpoint 1 IN.

This device has four:

| Endpoint | Type | Direction | Used for |
|---|---|---|---|
| `0x00` / `0x80` | control | both | Setup and configuration. Every USB device has it |
| `0x01` | bulk | OUT | Bytes from the computer to `usb_serial_getc` |
| `0x81` | bulk | IN | Bytes from `usb_serial_write` to the computer |
| `0x82` | interrupt | IN | Status events. The serial class requires it; we never send any |

The type says what kind of service the endpoint gets:

- **Control**: requests with a reply, like a function call.
- **Bulk**: reliable, uses whatever bandwidth is free, no timing guarantee. Good
  for serial ports and disks.
- **Interrupt**: small and polled at a guaranteed interval. Good for keyboards.
  (The name is historical: the host still polls.)
- **Isochronous**: guaranteed bandwidth, no retries. Good for audio. Not used here.

## Transfers, and the empty packet

A full-speed bulk packet holds at most 64 bytes, so anything longer is split:

```text
usb_serial_write of 150 bytes   ->   [64] [64] [22]
```

The receiver knows the transfer is over when it sees a packet **shorter than
64**. That has a corner case: what if there are exactly 128 bytes?

```text
usb_serial_write of 128 bytes   ->   [64] [64] [0]
```

After two full packets the host would keep waiting for more, so the device sends
a **zero-length packet** (ZLP) to say "that was all". Forgetting this is a classic
USB bug, where everything works except messages that are a multiple of 64 bytes.

## Control transfers

Endpoint 0 carries requests. Each starts with a `SETUP` packet of exactly 8 bytes:

| Bytes | Field | Example: "send me your device descriptor" |
|---|---|---|
| 0 | `bmRequestType`: direction, kind, recipient | `0x80` (to host, standard, device) |
| 1 | `bRequest`: which request | `0x06` (GET_DESCRIPTOR) |
| 2-3 | `wValue`: argument | `0x0100` (type 1 = device) |
| 4-5 | `wIndex`: argument | `0x0000` |
| 6-7 | `wLength`: how many bytes of data, at most | `0x0012` (18) |

Then come up to two more stages: the **data**, if there is any, and a **status**
packet in the opposite direction that means "done".

```text
SETUP   host   -> 80 06 00 01 00 00 12 00     what is your device descriptor?
DATA    device -> 12 01 00 02 02 00 00 40 ... here are its 18 bytes
STATUS  host   -> (empty)                     thanks, done
```

## Descriptors

A device describes itself with small binary structures called descriptors. They
form a tree. This is all of ours:

```text
Device                    USB 2.0, class CDC, VID 1209, PID 0001
├── Strings               "stm32-fw", "stm32-fw USB serial port device"
└── Configuration 1       bus powered, 100 mA
    ├── Interface 0       control: "I am a serial port" (CDC ACM)
    │   └── Endpoint 0x82   interrupt IN, 8 bytes
    └── Interface 1       data
        ├── Endpoint 0x01   bulk OUT, 64 bytes
        └── Endpoint 0x81   bulk IN, 64 bytes
```

- The **device** descriptor says who it is. The vendor and product ID (VID, PID)
  are what `lsusb` prints.
- A **configuration** is one way the device can operate. Almost all devices have
  exactly one.
- An **interface** is one function of the device. A webcam with a microphone has
  separate interfaces for video and audio. A serial port happens to use two.
- **Endpoints** belong to interfaces.

You can see the real thing with `lsusb -v -d 1209:0001`, and the bytes themselves
are in `drivers/usb_serial.c`.

## Enumeration: what happens when you plug it in

In the first fraction of a second, over endpoint 0:

```text
 1. device pulls D+ high                     "something is here, and it is full speed"
 2. host resets the bus                      device is now at address 0
 3. GET_DESCRIPTOR device                    "who are you?"
 4. SET_ADDRESS 14                           "from now on, you are number 14"
 5. GET_DESCRIPTOR configuration             "what can you do?"          (67 bytes)
 6. GET_DESCRIPTOR string 1, string 2        "what are you called?"
 7. SET_CONFIGURATION 1                      "good, start working"
                                             endpoints 0x01, 0x81, 0x82 now exist
 8. the OS sees class CDC ACM                loads cdc_acm, creates /dev/ttyACM*
```

Hosts vary the order and repeat steps. One detail of step 4 matters to anyone
writing a driver: the status packet of `SET_ADDRESS` still belongs to the old
address.

## Classes: how it becomes a serial port

Everything so far is the same for a keyboard or a disk. What makes this a serial
port is its **class**, CDC ACM (Communications Device Class, Abstract Control
Model). A class defines which interfaces and endpoints a kind of device has and
what extra requests it understands, so one driver in the OS works for all of them.

CDC ACM adds these control requests:

| Request | Sent when a program | What this device does |
|---|---|---|
| `SET_LINE_CODING` | sets the baud rate, parity, ... | Stores it and otherwise ignores it: there is no UART |
| `GET_LINE_CODING` | reads them back | Returns what was stored |
| `SET_CONTROL_LINE_STATE` | opens or closes the port (DTR) | This is what `usb_serial_connected()` reports |
| `SEND_BREAK` | sends a break | Accepts it, does nothing |

That is why the baud rate you pick in `picocom` makes no difference. The bytes
never travel at 115200 baud; they travel in bulk packets at 12 Mbit/s.

## Halt, reset, suspend

- **Halt.** An endpoint can be put in a state where it answers `STALL` to
  everything, until the host sends `CLEAR_FEATURE(ENDPOINT_HALT)`. Clearing it
  also resets the data toggle to `DATA0`.
- **Bus reset.** The host can reset the device at any time. It forgets its
  address and configuration, and enumeration starts again.
- **Suspend.** If the bus is silent for 3 ms (the host normally sends something
  every millisecond), the device must go quiet. It wakes when traffic returns.

## Where each part is in the code

| Topic | File |
|---|---|
| Packets, handshakes, data toggle, registers | `drivers/usb_fs.c` (L552, G564), `drivers/usb_otg.c` (F401), and mostly the hardware itself |
| The interface between the two halves | `include/usb_dcd.h` |
| Control transfers, standard requests, enumeration, halt, alternate settings | `drivers/usb_core.c`, with its public side in `include/usb.h` |
| Descriptors, CDC requests, bulk data, the empty packet | `drivers/usb_serial.c` |

A good order for reading the code: `usb_event_setup` in `usb_core.c`, which every
request goes through, then `kick_tx` in `usb_serial.c`, which is the whole send
path.

## Seeing it yourself

On Linux:

```sh
lsusb -v -d 1209:0001          # the descriptors, decoded
sudo dmesg -w                  # watch it enumerate as you plug it in
sudo modprobe usbmon           # then capture on usbmon* in Wireshark: every transfer
```

## Further reading

- [USB in a NutShell](https://www.beyondlogic.org/usbnutshell/usb1.shtml), a good
  longer introduction
- [USB 2.0 specification](https://www.usb.org/document-library/usb-20-specification);
  chapter 9 covers requests and descriptors
- [CDC class specification](https://www.usb.org/document-library/class-definitions-communication-devices-12),
  including the PSTN subclass that defines ACM
