# DMA

`dma.h`: move data between a peripheral and memory while the CPU does something
else. Use it through the peripheral calls:

| Call | Does |
|---|---|
| `uart_write_dma(stem, data, len)` | Sends in the background |
| `uart_read_dma(stem, buf, len)` | Receives `len` bytes |
| `uart_read_dma_circular(stem, buf, len)` | Receives for ever into a ring |
| `uart_stop_dma(stem)` | Stops both directions |
| `spi_transfer_dma(stem, tx, rx, len)` | Full duplex; `tx` or `rx` may be `NULL` |
| `spi_dma_wait(stem)` | Ends it, required after every `spi_transfer_dma` |
| `adc_start_dma(stem, channel, buf, count)` | Converts over and over into a ring of `uint16_t` |
| `adc_stop_dma(stem)` | Stops |

Initialise the peripheral first (`uart_init`, `spi_init`, `adc_init`).

## UART, start to finish

There is no separate DMA setup call. Initialise the UART as usual; each
`uart_*_dma` call enables the DMA clock, picks the channel and starts it.

This whole `app/main.c` uses the console port, so it needs no wiring. It sends a
message by DMA, then echoes what you type, received by DMA.

```c
#include "clock.h"
#include "console.h"
#include "fw_time.h"
#include "gpio.h"
#include "uart.h"

/* The console's DMA routes. For another port write UART_USART1_TX_DMA etc. */
#define TX_DMA FW_XCAT(BOARD_CONSOLE, _TX_DMA)
#define RX_DMA FW_XCAT(BOARD_CONSOLE, _RX_DMA)

static const char hello[] = "sent by DMA\r\n";
static uint8_t ring[64];

int main(void)
{
    board_early_init();
    clock_init();
    pins_init();
    time_init();
    console_init(); /* does the uart_init() of this port */
    __enable_irq();

    uart_write_dma(BOARD_CONSOLE, hello, sizeof hello - 1u);
    dma_wait(TX_DMA); /* returns when the DMA has read the whole buffer */

    uart_read_dma_circular(BOARD_CONSOLE, ring, sizeof ring);
    size_t tail = 0;
    for (;;) {
        /* The DMA writes at `head`; everything before it is new. */
        size_t head = (sizeof ring - dma_remaining(RX_DMA)) % sizeof ring;
        while (tail != head) {
            console_putc((char)ring[tail]);
            tail = (tail + 1u) % sizeof ring;
        }
    }
}
```

For another port, replace `console_init()` with
`uart_init(UART_USART1, 115200u)`, add its TX and RX pins to `BOARD_PINS`, and
use `UART_USART1` in place of `BOARD_CONSOLE`.

- Do not send with `console_puts` or `uart_write` while a DMA send is running.
- The ring is overwritten if you do not read it in time, without any warning.
- With TrustZone this is the non-secure `main`: leave out `clock_init()`.

## ADC with a handler

```c
static uint16_t samples[64];

static void on_samples(uint32_t events)
{
    if (events & DMA_EV_HALF) { /* samples[0..31] are ready */ }
    if (events & DMA_EV_DONE) { /* samples[32..63] are ready */ }
}

adc_init(ADC_ADC1);
dma_on_event(ADC_ADC1_DMA, 2u, on_samples);   /* before starting */
adc_start_dma(ADC_ADC1, 4u, samples, 64u);
```

## Channel calls

| Function | Does |
|---|---|
| `dma_wait(route)` | Until done; error or no progress for `CFG_IO_TIMEOUT_MS` stops it |
| `dma_events(route)` | `DMA_EV_HALF`, `DMA_EV_DONE`, `DMA_EV_ERROR` since the start |
| `dma_remaining(route)` | Items still to move |
| `dma_stop(route)` | Stops the channel |
| `dma_on_event(route, priority, handler)` | Calls `handler(events)` from the interrupt |
| `dma_start(route, periph, mem, count, flags)` | A transfer of your own |

`route` is `<stem>_TX_DMA`, `<stem>_RX_DMA` or `ADC_ADC1_DMA`.

## Routes

Each route is `DMA_ROUTE(controller, channel, request)`, on F4 a stream. Two
transfers cannot use one channel at a time:

| Family | Shared by default |
|---|---|
| F0 | fixed wiring: USART1 with SPI1 (channels 2 and 3), USART2 with SPI2 (channels 4 and 5) |
| G0 | USART1 with SPI2 |
| F4 | USART1 TX with USART6 TX |
| L5, G5 | none |

To move one, define it in `board.h` or with `EXTRA_CFLAGS`, for example
`#define UART_USART1_TX_DMA DMA_ROUTE(1, 2, 51)`. G0, L5 and G5 route any
request to any channel; on F0 and F4 the reference manual's table says which
are allowed.

## Rules

- Buffers must stay valid until the transfer ends: not on a stack you leave.
- At most 65535 bytes per transfer.
- A running transfer on the same channel is cut off by a new start. Stop the ADC
  before starting it again, and do not call `adc_read` while it streams.
- `uart_read_dma*` turns off `uart_rx_start` reception on that port.
- After `uart_write_dma`, `dma_wait` then `uart_flush` if the line must be idle.
- A `DMA*_IRQHandler` of your own replaces the driver's handler.
- TrustZone: use DMA from the non-secure image only, and list the channel's
  interrupt in `BOARD_TZ_NS_IRQS`.

## Useful macros

| Name | Gives |
|---|---|
| `DMA_ROUTE(ctrl, ch, req)` | A route |
| `DMA_ROUTE_CTRL/CH/REQ(route)` | Its parts |
| `DMA_TO_PERIPH`, `DMA_FROM_PERIPH` | Direction for `dma_start` |
| `DMA_MEM_INC`, `DMA_CIRCULAR`, `DMA_16BIT`, `DMA_32BIT` | Other flags |
