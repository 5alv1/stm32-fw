/* uart.c - polled UART on any instance (see uart.h). */
#include "uart.h"

#if FW_USART_VERSION == 1
#include "usart_v1.h"
#else
#include "usart_v2.h"
#endif

void uart_setup(USART_TypeDef *u, uint32_t brr)
{
    usart_ll_init(u, brr, false);
}

enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        uint32_t start = millis();
        while (!usart_ll_tx_ready(u)) {
            if (millis() - start >= CFG_IO_TIMEOUT_MS) {
                return FW_ERR_TIMEOUT;
            }
        }
        usart_ll_tx(u, p[i]);
    }
    return FW_OK;
}

int uart_getc(USART_TypeDef *u)
{
    return usart_ll_rx_irq(u); /* same flag handling, polled */
}

enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len)
{
    uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        uint32_t start = millis();
        int c;
        while ((c = uart_getc(u)) < 0) {
            if (millis() - start >= CFG_IO_TIMEOUT_MS) {
                return FW_ERR_TIMEOUT;
            }
        }
        p[i] = (uint8_t)c;
    }
    return FW_OK;
}
