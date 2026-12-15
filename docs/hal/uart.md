# UART and console

Frames are 8 data bits, no parity, 1 stop bit.

## Console (`console.h`)

The board's debug port (`BOARD_CONSOLE` in `board.h`), wired to the ST-LINK
virtual COM port on the Nucleo boards. Read it with `./fw monitor`.

| Function | Does |
|---|---|
| `void console_init(void)` | Sets up the port and its receive interrupt |
| `void console_putc(char c)` | Sends a character; `\n` goes out as `\r\n` |
| `void console_puts(const char *s)` | Sends a string |
| `void console_flush(void)` | Waits until everything sent has left |
| `void console_put_u32(uint32_t v)` | Sends a decimal number |
| `void console_put_hex(uint32_t v)` | Sends `0x` and 8 hex digits |
| `int console_getc(void)` | Next received byte, or -1 if none; never blocks |

Received bytes go into a buffer of `CFG_CONSOLE_RX_BUF` bytes. When it is full,
new bytes are dropped. Sending waits for the hardware without a timeout.

```c
int c = console_getc();
if (c >= 0) {
    console_putc((char)c);
}
```

## Other ports (`uart.h`)

Sending is polled. Receiving is polled too, unless you give the port a buffer
(below). Do not `uart_init` the console's instance a second time.

| Function | Does |
|---|---|
| `uart_init(stem, baud)` | Enables the clock and sets the speed |
| `enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len)` | Sends `len` bytes |
| `enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len)` | Receives exactly `len` bytes |
| `int uart_getc(USART_TypeDef *u)` | A received byte, or -1 if none |
| `enum fw_status uart_flush(USART_TypeDef *u)` | Waits until the last byte has left |
| `uart_rx_start(stem, buf, priority)` | Receives into `buf` from the interrupt, see below |
| `void uart_rx_stop(USART_TypeDef *u)` | Back to polled reception |
| `uint32_t uart_rx_lost(USART_TypeDef *u)` | Bytes lost since `uart_rx_start` |

```c
uart_init(UART_USART1, 9600u);
uart_write(USART1, "AT\r\n", 4);

uint8_t reply[2];
if (uart_read(USART1, reply, sizeof reply) == FW_OK) {
    /* got both bytes */
}
```

- Add TX and RX to `BOARD_PINS` as `AF` pins.
- A baud rate the port cannot make stops the build. With `<stem>_CLK_HZ` as
  the clock, a USART reaches about `clock / 65535` up to `clock / 16`, an LPUART
  `clock / 4096` up to `clock / 3`. The same holds for `CFG_CONSOLE_BAUD`. At a
  high clock, the slowest rates are out of reach: 1200 baud needs a port clock
  under 78 MHz.
- `uart_write` returns once the last byte is handed to the hardware, which may
  still be sending it.
- Without `uart_rx_start`, reception is not buffered: bytes that arrive while you
  are not reading can be lost.
- When `uart_read` times out, you are not told how many bytes arrived.

## Interrupt-driven receive

```c
static uint8_t rx[64];   /* an array whose size is a power of two */

uart_init(UART_USART1, 115200u);
uart_rx_start(UART_USART1, rx, 2u);          /* interrupt priority 2 */

int c = uart_getc(USART1);                   /* from the buffer */
```

`uart_getc` and `uart_read` now take bytes from the buffer. To be told when a
byte arrives, pass a function as a fourth argument; it runs in the interrupt,
after the byte is stored.

```c
static volatile bool arrived;
static void on_byte(void) { arrived = true; }

uart_rx_start(UART_USART1, rx, 2u, on_byte);
```

- Call `uart_init` first. Calling it again returns the port to polled reception.
- A full buffer drops new bytes and counts them in `uart_rx_lost`. An overrun
  in the hardware (the interrupt was held off too long) counts as one.
- Framing, noise and parity errors are not reported: the byte is delivered as
  received, and only an overrun is counted. A link that needs to know has to
  check the data itself (a checksum).
- `uart_rx_stop` (and `uart_read_dma*`, which calls it) masks the receive
  interrupt. One that was already pending in the NVIC still reaches the
  driver's handler: it then returns and leaves the byte for polled reading.
- Read the buffer from one place only: the main loop, or one handler.
- A `UART_USART1_ISR` of your own replaces the driver's handler; the buffer
  then stays empty and the hardware is yours to read.
- With TrustZone, list the port's interrupt in `CFG_TZ_NS_IRQS` if the
  non-secure image uses it.

## In the background

`uart_write_dma` and `uart_read_dma` need no setup beyond `uart_init`. There is a
complete program under [UART, start to finish](dma.md#uart-start-to-finish).

## Instances

| Family | Stems |
|---|---|
| F0, G0 | `UART_USART1`, `UART_USART2` |
| F4 | `UART_USART1`, `UART_USART2`, `UART_USART6` |
| L5 | `UART_USART1`, `UART_USART2`, `UART_USART3`, `UART_LPUART1` |
| G5 | `UART_USART1`, `UART_USART2`, `UART_LPUART1` |

## Useful macros

| Macro | Gives |
|---|---|
| `UART_BRR(stem, baud)` | Value of the baud rate register |
| `UART_BRR_OK(stem, baud)` | Whether that value fits the port's register |
| `<stem>_CLK_HZ` | Clock feeding that port |
| `BOARD_CONSOLE` | The stem of the console's port, from `board.h` |

The speed you actually get:

```c
#define REAL_BAUD (UART_USART1_BRR_MUL * UART_USART1_CLK_HZ / UART_BRR(UART_USART1, 115200u))
```
