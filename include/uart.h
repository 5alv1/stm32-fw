/* uart.h - USART/LPUART on any instance chip.h describes.
 *
 *   uart_init(UART_USART1, 115200u);          // baud must be a constant
 *   uart_write(USART1, "hi", 2);
 *
 * Reception is polled unless you give the port a buffer, after uart_init():
 *
 *   static uint8_t rx[64];                    // size: a power of two
 *   uart_rx_start(UART_USART1, rx, 2u);       // interrupt priority 2
 *
 * From then on uart_getc() and uart_read() take bytes from the buffer. A fourth
 * argument names a function that the interrupt calls after storing a byte.
 * A UART_<INST>_ISR of your own replaces the driver's handler entirely.
 *
 * Add the TX/RX pins to BOARD_PINS. The instance named by BOARD_CONSOLE
 * belongs to console.h: don't uart_init() or uart_rx_start() it. */
#ifndef FW_UART_H
#define FW_UART_H

#include "dma.h"
#include "status.h"
#include "tz_periph.h"

/* Divider for a UART_<INST> stem, computed by the compiler. */
#define UART_BRR(inst, baud)                                                        \
    ((uint32_t)(((uint64_t)FW_XCAT(inst, _BRR_MUL) * FW_XCAT(inst, _CLK_HZ) +       \
                 (baud) / 2u) / (baud)))

/* Whether the divider fits: USART_BRR has 16 bits, from 16 up. An LPUART
 * (BRR_MUL 256) has 20, and values under 0x300 are forbidden. */
#define UART_BRR_OK(inst, baud)                                                     \
    (UART_BRR(inst, baud) >= (FW_XCAT(inst, _BRR_MUL) == 256u ? 0x300u : 16u) &&    \
     UART_BRR(inst, baud) <= (FW_XCAT(inst, _BRR_MUL) == 256u ? 0xFFFFFu : 0xFFFFu))

#define uart_init(inst, baud)                                                       \
    do {                                                                            \
        FW_STATIC_ASSERT(UART_BRR_OK(inst, baud),                                   \
                         "baud rate not reachable from this peripheral clock");     \
        FW_CHECK_NS_PERIPH(inst);                                                  \
        FW_XCAT(inst, _CLK_ENABLE)();                                               \
        uart_setup(FW_XCAT(inst, _REG), UART_BRR(inst, baud));                      \
    } while (0)

/* uart_rx_start(inst, buf, priority[, handler]); buf is a uint8_t array. */
#define uart_rx_start(inst, buf, ...) \
    FW_PICK2(__VA_ARGS__, FW_UART_RX_FN, FW_UART_RX, )(inst, buf, __VA_ARGS__)

#define FW_UART_RX(inst, buf, priority) FW_UART_RX_FN(inst, buf, priority, NULL)

#define FW_UART_RX_FN(inst, buf, priority, handler)                               \
    do {                                                                          \
        FW_STATIC_ASSERT(!__builtin_types_compatible_p(__typeof__(buf),           \
                                                       __typeof__(&(buf)[0])),    \
                         "uart_rx_start needs an array, not a pointer");          \
        FW_STATIC_ASSERT(sizeof(buf) >= 2u && (sizeof(buf) & (sizeof(buf) - 1u)) == 0u, \
                         "UART RX buffer size must be a power of two");           \
        FW_CHECK_NS_IRQ(FW_XCAT(inst, _IRQN));                                    \
        uart_rx_setup(FW_XCAT(inst, _REG), (buf), sizeof(buf), (handler));        \
        NVIC_SetPriority(FW_XCAT(inst, _IRQN), (priority));                       \
        NVIC_EnableIRQ(FW_XCAT(inst, _IRQN));                                     \
    } while (0)

/* Sends from `data` in the background: dma_wait(<inst>_TX_DMA), then
 * uart_flush() if the line must be idle. */
#define uart_write_dma(inst, data, len) \
    uart_dma_tx(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), (data), (len))
/* Receives `len` bytes into `buf`: dma_wait(<inst>_RX_DMA). */
#define uart_read_dma(inst, buf, len) \
    uart_dma_rx(FW_XCAT(inst, _REG), FW_XCAT(inst, _RX_DMA), (buf), (len), 0u)
/* Receives for ever into the ring `buf`; the next byte goes to
 * len - dma_remaining(<inst>_RX_DMA). */
#define uart_read_dma_circular(inst, buf, len) \
    uart_dma_rx(FW_XCAT(inst, _REG), FW_XCAT(inst, _RX_DMA), (buf), (len), DMA_CIRCULAR)
#define uart_stop_dma(inst) \
    uart_dma_stop(FW_XCAT(inst, _REG), FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA))

enum fw_status uart_dma_tx(USART_TypeDef *u, uint32_t route, const void *data, size_t len);
enum fw_status uart_dma_rx(USART_TypeDef *u, uint32_t route, void *buf, size_t len, uint32_t flags);
void uart_dma_stop(USART_TypeDef *u, uint32_t tx_route, uint32_t rx_route);

void uart_setup(USART_TypeDef *u, uint32_t brr);
/* What uart_rx_start() calls; `size` must be a power of two. */
void uart_rx_setup(USART_TypeDef *u, uint8_t *buf, size_t size, void (*handler)(void));
/* Back to polled reception; bytes still in the buffer are dropped. */
void uart_rx_stop(USART_TypeDef *u);
/* Bytes lost since uart_rx_start(): buffer full, or the interrupt came late. */
uint32_t uart_rx_lost(USART_TypeDef *u);
enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len);
/* Returns once the last byte has left the pin. */
enum fw_status uart_flush(USART_TypeDef *u);
/* Fills the whole buffer, or returns FW_ERR_TIMEOUT. */
enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len);
/* Returns a received byte, or -1 if none is waiting. */
int uart_getc(USART_TypeDef *u);

#endif
