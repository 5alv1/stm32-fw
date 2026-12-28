# I2C

Header: `i2c.h`. Controller (master) and target (slave), 7-bit addresses, up to
400 kHz. Transfers can run in the background, by interrupt or by DMA.

## `i2c_init(stem, bus_hz[, scl, sda])`

`bus_hz` is a constant, typically `100000u` or `400000u`. The real bus runs a
little slower than asked. On every family but F4, the timing allows for SCL and
SDA edges as slow as the I2C bus permits (1000 ns rise at 100 kHz, 300 ns rise
at 400 kHz, 300 ns fall).

On the F4, between 88 and 100 kHz the setup time of a repeated START can be
slightly short (ES0287 2.9.4); use 88 kHz or 400 kHz if a device minds.

## Stuck bus

A reset or a lost connection in the middle of a transfer can leave a device
holding SDA low: it waits for clocks that never come, and resetting the MCU or
its I2C block does not help. Pass the pins to `i2c_init` to free the bus first:

```c
i2c_init(I2C_I2C1, 100000u, PIN_SCL, PIN_SDA);
```

This calls `i2c_bus_recover(scl, sda)`, which can also be called on its own, for
example after `FW_ERR_TIMEOUT`. It drives the pins as open-drain GPIOs at up to
100 kHz, clocks SCL until SDA is free, sends a STOP and puts the pins' mode
back. Configure the pins (`AF`, `OD`, any pull-up) **before** the call: without a
pull-up the lines never rise. Don't call it while a transfer runs, or on a bus
with a second controller.

It returns `FW_OK`, or `FW_ERR_TIMEOUT` if a line stays low (`i2c_init` ignores
this; the first transfer then fails). A device cut off while being written may
take the STOP's clock pulse as one data bit, which it discards at the STOP.

## Transfers

`addr` is the 7-bit address, **not** shifted.

| Function | On the bus |
|---|---|
| `i2c_write(i2c, addr, data, len)` | START, write, STOP |
| `i2c_read(i2c, addr, data, len)` | START, read, STOP; with `len` 0 nothing happens |
| `i2c_write_read(i2c, addr, tx, tx_len, rx, rx_len)` | START, write, repeated START, read, STOP |

All return `enum fw_status`:

| Result | Meaning |
|---|---|
| `FW_ERR_NACK` | No device answered, or it refused a byte |
| `FW_ERR_BUS` | Lost arbitration; the driver reset the peripheral |
| `FW_ERR_TIMEOUT` | Stuck bus or clock stretched too long; the driver reset the peripheral |

A bus error flag alone does not end a transfer: ST's errata say the controller
raises it spuriously in master mode (ES0219, ES0448, ES0656, ES0287), so the
driver clears it and goes on. A real one that stops the transfer shows up as
`FW_ERR_TIMEOUT`; lost arbitration is still `FW_ERR_BUS`.

Reads over 255 bytes on F0, G0, G5 and L5 are split with the block's reload
mode. ES0219 2.8.7 (F030): if the driver reads byte 254 of a part only after
byte 255 has arrived, byte 255 is held back; the driver reloads and goes on. If
that read falls in the four APB clocks before byte 255 completes, the byte is
lost and the call returns `FW_ERR_TIMEOUT`. Where that matters, read in calls of
at most 255 bytes.

## Transfers in the background

The blocking calls above wait. These start the transfer and return; the I2C
interrupt moves the bytes and ends it. Call `i2c_irq_enable(stem, priority)`
once after `i2c_init`; it enables the controller's lines (event and error: one
line on F0 and G0, two on F4, L5 and G5). In a TrustZone build both must be in
`CFG_TZ_NS_IRQS`, or the build stops.

| Function | On the bus |
|---|---|
| `i2c_write_it(i2c, addr, data, len, done)` | as `i2c_write`; `len` 0 probes the address |
| `i2c_read_it(i2c, addr, data, len, done)` | as `i2c_read` |
| `i2c_write_read_it(i2c, addr, tx, tx_len, rx, rx_len, done)` | as `i2c_write_read` |
| `i2c_write_dma(stem, addr, data, len, done)` | as `i2c_write_it`, the bytes move by DMA |
| `i2c_read_dma(stem, addr, buf, len, done)` | |
| `i2c_write_read_dma(stem, addr, tx, tx_len, rx, rx_len, done)` | |
| `i2c_busy(i2c)` | True until `done` has run |
| `i2c_wait(i2c)` | Waits, returns the result; gives up and aborts after `CFG_IO_TIMEOUT_MS` without progress |
| `i2c_abort(i2c)` | Resets the controller; `done` does not run |

`done(i2c, status, count)` is optional (`NULL`). It runs from the interrupt,
after the controller is idle, so it may start the next transfer (on F4, after
a short wait for the STOP to finish). `status` is what the blocking call would
return (`FW_OK`, `FW_ERR_NACK`, `FW_ERR_BUS`); `count` is the bytes moved, on a
NACK those the device took. A start that cannot go returns at once and touches
nothing: `FW_ERR_BUSY` (a transfer or a target transaction is running, or the
bus is in use) or `FW_ERR_RANGE` (more than 65535 bytes in a DMA phase). The
blocking calls return `FW_ERR_BUSY` while a background transfer runs.

The buffers must stay valid until `done` runs. Reads and writes over 255 bytes
work as the blocking ones do. With DMA, the route is `<stem>_TX_DMA` /
`<stem>_RX_DMA` (see [DMA](dma.md): name them in `CFG_DMA_USES`); the I2C
interrupt still ends the transfer, so `i2c_irq_enable` is needed. A DMA error
is not reported on the F0, G0, L5 and G5 (the transfer then ends in
`i2c_wait`'s timeout); on the F4 it is `FW_ERR_BUS`.

Ending a DMA transfer stops its channel, which waits on `millis()` for a
moment: give the I2C interrupt a priority that SysTick can preempt (a larger
number than SysTick's), as for any blocking call from an interrupt.

```c
static uint8_t reg = 0x3B, buf[6];
static volatile bool ready;

static void done(I2C_TypeDef *i2c, enum fw_status st, size_t n)
{
    ready = st == FW_OK;
}

i2c_init(I2C_I2C1, 400000u);
i2c_irq_enable(I2C_I2C1, 2u);
i2c_write_read_dma(I2C_I2C1, 0x68, &reg, 1, buf, sizeof buf, done);
```

## Target mode

`i2c_target_listen(stem, addr, handler, priority)` makes the controller answer
the 7-bit address `addr` (0x08 to 0x77); `i2c_target_stop(i2c)` ends it. The
controller can still be a master meanwhile (background or blocking). The handler
runs from the interrupt:

| Event | Meaning | What to do |
|---|---|---|
| `I2C_TARGET_WRITE_REQ` | The master writes to us | `i2c_target_rx(i2c, buf, len)` |
| `I2C_TARGET_WRITE_DONE` | The write ended, by STOP or repeated START; `count` bytes arrived | Use the data |
| `I2C_TARGET_READ_REQ` | The master reads from us | `i2c_target_tx(i2c, data, len)` |
| `I2C_TARGET_READ_DONE` | The read ended; `count` bytes were sent | |

The clock is held low until the handler returns from a `*_REQ`, so keep it
short. The "write a register number, then read" pattern shows as WRITE_REQ,
WRITE_DONE, READ_REQ, READ_DONE. Bytes the buffer cannot take are NACKed (F4:
ACK off after the last that fits) or dropped; a master that reads past the data
gets 0xFF. `i2c_target_lost(i2c)` counts both. 10-bit addresses, a second
address and general call are not supported.

```c
static uint8_t regs[16], in[4];

static void on_i2c(I2C_TypeDef *i2c, enum i2c_target_event ev, size_t n)
{
    static uint8_t ptr;
    if (ev == I2C_TARGET_WRITE_REQ) {
        i2c_target_rx(i2c, in, sizeof in);
    } else if (ev == I2C_TARGET_WRITE_DONE && n > 0) {
        ptr = in[0] % sizeof regs;
    } else if (ev == I2C_TARGET_READ_REQ) {
        i2c_target_tx(i2c, &regs[ptr], sizeof regs - ptr);
    }
}

i2c_init(I2C_I2C1, 100000u);
i2c_target_listen(I2C_I2C1, 0x42, on_i2c, 3u);
```

An `I2C_<INST>_ISR` of your own (and `_ER_ISR` where the chip has an error
line) replaces the driver's handler.

## Examples

SCL and SDA go in `BOARD_PINS` as `AF`, `OD` pins. Use external pull-ups; the
internal ones (`UP`) only do for short wires at low speed.

Reading registers of a sensor:

```c
uint8_t reg = 0x3B, buf[6];

i2c_init(I2C_I2C1, 100000u);
if (i2c_write_read(I2C1, 0x68, &reg, 1, buf, sizeof buf) != FW_OK) {
    /* handle it */
}
```

Scanning the bus, using a write of length 0. On the ISR/TIMINGR block (F0, G0,
G5, L5) this is ST's address probe (as `HAL_I2C_IsDeviceReady`): NBYTES = 0 with
AUTOEND, ended by the STOP the block sends itself after the ACK or the NACK:

```c
for (uint8_t a = 0x08; a < 0x78; a++) {
    if (i2c_write(I2C1, a, NULL, 0) == FW_OK) {
        console_put_hex(a);
        console_puts("\n");
    }
}
```

Instances: `I2C_I2C1`, `I2C_I2C2`.

## Useful macros

| Macro | Gives |
|---|---|
| `I2C_TIMING_CHECK(clk, hz)` | Stops the build if `hz` cannot be made from `clk` |
| `I2C_TIMING(clk, hz)` | The timing word `i2c_init` passes to the driver; its layout depends on the chip |
| `<stem>_CLK_HZ` | Clock feeding that bus |
| `<stem>_IRQN`, `<stem>_ER_IRQN` | The controller's event and error interrupt numbers (the same on F0 and G0) |
| `<stem>_ISR`, `<stem>_ER_ISR` | Names of the handlers (`_ER_ISR` only where the chip has two lines) |
| `<stem>_TX_DMA`, `<stem>_RX_DMA` | DMA routes |

```c
I2C_TIMING_CHECK(I2C_I2C1_CLK_HZ, 400000u);
```
