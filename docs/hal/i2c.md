# I2C

Header: `i2c.h`. Controller (master) only, 7-bit addresses, up to 400 kHz.

## `i2c_init(stem, bus_hz)`

`bus_hz` is a constant, typically `100000u` or `400000u`. The real bus runs a
little slower than asked. On every family but F4, the timing allows for SCL and
SDA edges as slow as the I2C bus permits (1000 ns rise at 100 kHz, 300 ns rise
at 400 kHz, 300 ns fall).

On the F4, between 88 and 100 kHz the setup time of a repeated START can be
slightly short (ES0287 2.9.4); use 88 kHz or 400 kHz if a device minds.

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

```c
I2C_TIMING_CHECK(I2C_I2C1_CLK_HZ, 400000u);
```
