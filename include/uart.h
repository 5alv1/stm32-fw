/* uart.h - polled USART/LPUART on any instance chip.h describes.
 *
 *   uart_init(UART_USART1, 115200u);          // baud must be a constant
 *   uart_write(USART1, "hi", 2);
 *
 * Add the TX/RX pins to BOARD_PINS. The instance named by BOARD_CONSOLE
 * belongs to console.h: don't uart_init() it a second time. */
#ifndef FW_UART_H
#define FW_UART_H

#include "status.h"

/* Divider for a UART_<INST> stem, computed by the compiler. */
#define UART_BRR(inst, baud)                                                        \
    ((uint32_t)(((uint64_t)FW_XCAT(inst, _BRR_MUL) * FW_XCAT(inst, _CLK_HZ) +       \
                 (baud) / 2u) / (baud)))

#define uart_init(inst, baud)                                                       \
    do {                                                                            \
        FW_STATIC_ASSERT(UART_BRR(inst, baud) >= 16u && UART_BRR(inst, baud) <= 0xFFFFFu, \
                         "baud rate not reachable from this peripheral clock");     \
        FW_XCAT(inst, _CLK_ENABLE)();                                               \
        uart_setup(FW_XCAT(inst, _REG), UART_BRR(inst, baud));                      \
    } while (0)

void uart_setup(USART_TypeDef *u, uint32_t brr);
enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len);
/* Fills the whole buffer, or returns FW_ERR_TIMEOUT. */
enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len);
/* Returns a received byte, or -1 if none is waiting. */
int uart_getc(USART_TypeDef *u);

#endif
