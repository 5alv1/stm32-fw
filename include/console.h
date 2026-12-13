/* console.h - the board's debug UART (BOARD_CONSOLE), interrupt-driven RX. */
#ifndef FW_CONSOLE_H
#define FW_CONSOLE_H

#include "fw.h"

void console_init(void);
void console_putc(char c);
/* Returns once everything sent has left the pin (before pwr_stop()). */
void console_flush(void);
void console_puts(const char *s);
void console_put_u32(uint32_t v);
void console_put_hex(uint32_t v);
/* Returns the next received byte, or -1 if none is waiting. */
int console_getc(void);

#define console_init()                                    \
    do {                                                  \
        FW_CHECK_NS_IRQ(FW_XCAT(BOARD_CONSOLE, _IRQN));   \
        (console_init)();                                 \
    } while (0)

#endif
