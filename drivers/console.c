/* console.c - debug UART on whichever instance the board names.
 *
 * board.h:  #define BOARD_CONSOLE UART_USART2
 * chip.h:   UART_USART2_REG / _CLK_ENABLE() / _CLK_HZ / _IRQN / _ISR / _BRR_MUL
 * config.h: CFG_CONSOLE_BAUD, CFG_IRQ_PRIO_CONSOLE
 */
#include "console.h"

#if FW_USART_VERSION == 1
#include "usart_v1.h"
#else
#include "usart_v2.h"
#endif

#define CON_REG        FW_XCAT(BOARD_CONSOLE, _REG)
#define CON_CLK_ENABLE FW_XCAT(BOARD_CONSOLE, _CLK_ENABLE)
#define CON_CLK_HZ     FW_XCAT(BOARD_CONSOLE, _CLK_HZ)
#define CON_IRQN       FW_XCAT(BOARD_CONSOLE, _IRQN)
#define CON_ISR        FW_XCAT(BOARD_CONSOLE, _ISR)
#define CON_BRR_MUL    FW_XCAT(BOARD_CONSOLE, _BRR_MUL)

#ifndef CFG_CONSOLE_BAUD
#define CFG_CONSOLE_BAUD 115200u
#endif
#ifndef CFG_IRQ_PRIO_CONSOLE
#define CFG_IRQ_PRIO_CONSOLE 2u
#endif
#ifndef CFG_CONSOLE_RX_BUF
#define CFG_CONSOLE_RX_BUF 64u
#endif

/* Computed by the compiler: the clock is a constant, so no runtime division. */
#define CON_BRR \
    ((uint32_t)(((uint64_t)CON_BRR_MUL * CON_CLK_HZ + CFG_CONSOLE_BAUD / 2u) / CFG_CONSOLE_BAUD))

FW_STATIC_ASSERT(CON_BRR >= 16u && CON_BRR <= 0xFFFFFu,
                 "console baud rate not reachable from this peripheral clock");
FW_STATIC_ASSERT((CFG_CONSOLE_RX_BUF & (CFG_CONSOLE_RX_BUF - 1u)) == 0, "RX buffer must be 2^n");

static volatile uint8_t rx_buf[CFG_CONSOLE_RX_BUF];
static volatile uint32_t rx_head, rx_tail;

void console_init(void)
{
    CON_CLK_ENABLE();
    usart_ll_init(CON_REG, CON_BRR);
    NVIC_SetPriority(CON_IRQN, CFG_IRQ_PRIO_CONSOLE);
    NVIC_EnableIRQ(CON_IRQN);
}

void CON_ISR(void)
{
    int b = usart_ll_rx_irq(CON_REG);
    if (b >= 0 && rx_head - rx_tail < CFG_CONSOLE_RX_BUF) {
        rx_buf[rx_head++ & (CFG_CONSOLE_RX_BUF - 1u)] = (uint8_t)b;
    }
}

int console_getc(void)
{
    if (rx_tail == rx_head) {
        return -1;
    }
    return rx_buf[rx_tail++ & (CFG_CONSOLE_RX_BUF - 1u)];
}

void console_putc(char c)
{
    if (c == '\n') {
        console_putc('\r');
    }
    while (!usart_ll_tx_ready(CON_REG)) {
    }
    usart_ll_tx(CON_REG, (uint8_t)c);
}

void console_puts(const char *s)
{
    while (*s) {
        console_putc(*s++);
    }
}

void console_put_u32(uint32_t v)
{
    char buf[11];
    int i = 0;
    do {
        buf[i++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (i) {
        console_putc(buf[--i]);
    }
}

void console_put_hex(uint32_t v)
{
    console_puts("0x");
    for (int s = 28; s >= 0; s -= 4) {
        console_putc("0123456789abcdef"[(v >> s) & 0xFu]);
    }
}
