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

Polled. Do not `uart_init` the console's instance a second time.

| Function | Does |
|---|---|
| `uart_init(stem, baud)` | Enables the clock and sets the speed |
| `enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len)` | Sends `len` bytes |
| `enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len)` | Receives exactly `len` bytes |
| `int uart_getc(USART_TypeDef *u)` | A received byte, or -1 if none |

```c
uart_init(UART_USART1, 9600u);
uart_write(USART1, "AT\r\n", 4);

uint8_t reply[2];
if (uart_read(USART1, reply, sizeof reply) == FW_OK) {
    /* got both bytes */
}
```

- Add TX and RX to `BOARD_PINS` as `AF` pins.
- `uart_write` returns once the last byte is handed to the hardware, which may
  still be sending it.
- Reception is not buffered: bytes that arrive while you are not reading can be
  lost.
- When `uart_read` times out, you are not told how many bytes arrived.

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
| `<stem>_CLK_HZ` | Clock feeding that port |
| `BOARD_CONSOLE` | The stem of the console's port, from `board.h` |

The speed you actually get:

```c
#define REAL_BAUD (UART_USART1_BRR_MUL * UART_USART1_CLK_HZ / UART_BRR(UART_USART1, 115200u))
```
