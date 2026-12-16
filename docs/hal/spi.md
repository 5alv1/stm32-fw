# SPI

Header: `spi.h`. Controller (master) only, 8-bit frames, most significant bit
first.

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

The clock you actually get:

```c
#define SCK_HZ (SPI_SPI1_CLK_HZ / (2u << SPI_DIV_BITS(SPI_SPI1_CLK_HZ, 1000000u)))
```
