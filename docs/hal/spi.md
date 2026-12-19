# SPI

Header: `spi.h`. Controller (master) or target (slave), 8-bit frames, most
significant bit first. Transfers can run blocking, on DMA, or on the SPI
interrupt.

## `spi_init(stem, max_hz, mode)`

Picks the fastest clock that does not exceed `max_hz` (the bus clock divided by
2, 4, ... 256) and enables the peripheral.

| mode | CPOL | CPHA |
|---|---|---|
| 0 | 0 | 0 |
| 1 | 0 | 1 |
| 2 | 1 | 0 |
| 3 | 1 | 1 |

Both `max_hz` and `mode` must be constants. From `spi_init` on, the port
drives SCK and MOSI between transfers too, so they do not float while a device
is selected.

## `spi_transfer`

```c
enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len);
```

Full duplex: `len` bytes go out while `len` bytes come in. With `tx == NULL` it
sends `0xFF`; with `rx == NULL` it discards what arrives. After
`FW_ERR_TIMEOUT`, call `spi_init` again before reusing the port.

## Example

SCK, MISO and MOSI go in `BOARD_PINS` as `AF` pins. **Chip select is yours**: a
plain `OUT` pin, here named `CS`.

```c
static const uint8_t cmd[1] = {0x9F};
uint8_t id[3];

spi_init(SPI_SPI1, 1000000u, 0);
pin_write(PIN_CS, false);
spi_transfer(SPI1, cmd, NULL, sizeof cmd);
spi_transfer(SPI1, NULL, id, sizeof id);
pin_write(PIN_CS, true);
```

Instances: `SPI_SPI1`, `SPI_SPI2`.

On the F030 and F4, give the SCK pin `HIGH` speed: with a slower pad the last
received bit can be wrong at high bus clocks, whatever the SPI clock is
(ES0219 2.10.3, ES0287 2.11.4).

## Interrupt-driven transfers

`spi_transfer_irq` starts a transfer and returns; the SPI interrupt moves the
bytes and calls your function at the end.

```c
static volatile bool done;
static void on_done(enum fw_status st) { done = true; (void)st; }

spi_init(SPI_SPI1, 1000000u, 0);
spi_irq_enable(SPI_SPI1, 2u);                     /* once: priority 2 */

pin_write(PIN_CS, false);
spi_transfer_irq(SPI1, cmd, resp, sizeof cmd, on_done);
/* ... other work ... */
```

```c
enum fw_status spi_transfer_irq(SPI_TypeDef *s, const void *tx, void *rx, size_t len,
                                void (*done)(enum fw_status));
enum fw_status spi_irq_status(SPI_TypeDef *s);
void spi_irq_abort(SPI_TypeDef *s);
```

- Returns `FW_OK` (started), `FW_ERR_BUSY` (the last one still runs) or
  `FW_ERR_RANGE` (`len` is 0). `tx == NULL` sends `0xFF`, `rx == NULL` discards.
- `done(status)` runs in the interrupt: `FW_OK`, or `FW_ERR_BUS` for a receive
  overrun, a mode fault (a master whose NSS input went low) or `spi_irq_abort`.
  It may start the next transfer. `done` may be `NULL`.
- `spi_irq_status` is `FW_ERR_BUSY` while it runs, then the result.
- On a master, release chip select in `done` (or after `spi_irq_status` says it
  is over): the driver has waited for the clock to return to idle.
- `spi_irq_enable` is a build error in a TrustZone non-secure image unless
  `SPI_SPI1_IRQN` is in `CFG_TZ_NS_IRQS`. A `SPI_SPI1_ISR` of your own replaces
  the driver's handler.
- Not together with `spi_transfer_dma` on one port. The buffers must stay
  valid until it ends.
- The driver keeps the bytes sent at most two ahead of the ones received.

## Target mode

```c
spi_target_init(SPI_SPI1, 0, SPI_NSS_PIN);   /* mode 0, NSS frames the transaction */
spi_transfer_irq(SPI1, reply, request, 4u, on_done);
```

`spi_target_init(stem, mode, nss)` makes the port a target: SCK, MOSI and NSS
are inputs, MISO is driven while selected. There is no clock divider.

| `nss` | Meaning |
|---|---|
| `SPI_NSS_PIN` | The NSS pin (an `AF` pin in `BOARD_PINS`) selects the device; high means ignore the bus |
| `SPI_NSS_SOFT` | Always selected: for a bus with no select line |

`spi_transfer`, `spi_transfer_irq` and `spi_transfer_dma` work as for a master;
the clock comes from the other side, so `spi_transfer` returns `FW_ERR_TIMEOUT`
when no clock arrives within `CFG_IO_TIMEOUT_MS`, and does not wait for NSS to
rise afterwards. The first byte must be ready before the controller's first
clock: prefer `spi_transfer_irq` or DMA, which load it as soon as they start.
What a target sends when it is late is the chip's business: the G5 sends `0xFF`
(`UDRDR`); the other families send whatever the data register and shift register
hold. Not verified on hardware.

## With DMA

`spi_transfer_dma` with `spi_dma_wait`, see [DMA](dma.md).

A call that timed out can leave a received byte behind; the next `spi_transfer`
or DMA start empties the receive FIFO first. On the G5 `spi_dma_wait` also waits
for TXC (the last frame is on the bus) before it switches SPE off, as RM0514
55.4.13 requires, and returns `FW_ERR_TIMEOUT` if it never comes.

## Useful macros

| Macro | Gives |
|---|---|
| `SPI_DIV_BITS(clk, max_hz)` | `n` such that SCK is `clk / (2 << n)` |
| `<stem>_CLK_HZ` | Clock feeding that port |
| `<stem>_IRQN` | The port's interrupt, for `CFG_TZ_NS_IRQS` |
| `SPI_NSS_PIN`, `SPI_NSS_SOFT` | The `nss` argument of `spi_target_init` |

The clock you actually get:

```c
#define SCK_HZ (SPI_SPI1_CLK_HZ / (2u << SPI_DIV_BITS(SPI_SPI1_CLK_HZ, 1000000u)))
```
