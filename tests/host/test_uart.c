/* Interrupt-driven UART receive (drivers/uart.c). */
#include "sim.h"
#include "uart.h"

/* The names differ between families with and without a receive FIFO. */
#ifdef USART_CR1_RXNEIE
#define CR1_RXNE_IRQ USART_CR1_RXNEIE
#else
#define CR1_RXNE_IRQ USART_CR1_RXNEIE_RXFNEIE
#endif
#if FW_USART_VERSION == 2
#ifdef USART_ISR_RXNE
#define ISR_RXNE USART_ISR_RXNE
#else
#define ISR_RXNE USART_ISR_RXNE_RXFNE
#endif
#endif

static uint32_t calls;

static void on_byte(void)
{
    calls++;
}

/* The hardware receives `b`; `overrun` as if an earlier byte had been lost. */
static void arrive(uint8_t b, bool overrun)
{
#if FW_USART_VERSION == 1
    HW(USART1->SR) = USART_SR_RXNE | (overrun ? USART_SR_ORE : 0u);
    HW(USART1->DR) = b;
#else
    HW(USART1->ISR) = ISR_RXNE | (overrun ? USART_ISR_ORE : 0u);
    HW(USART1->RDR) = b;
#endif
}

static void quiet(void)
{
#if FW_USART_VERSION == 1
    HW(USART1->SR) = 0;
#else
    HW(USART1->ISR) = 0;
#endif
}

void UART_USART1_ISR(void);

static void interrupt(uint8_t b)
{
    arrive(b, false);
    UART_USART1_ISR();
    quiet();
}

int main(void)
{
    static uint8_t rx[4];
    uint8_t got[4];

    uart_init(UART_USART1, 115200u);
    CHECK(USART1->BRR == UART_BRR(UART_USART1, 115200u));

    /* Polled: straight from the hardware. */
    arrive('p', false);
    CHECK(uart_getc(USART1) == 'p');
    quiet();
    CHECK(uart_getc(USART1) == -1);

    uart_rx_start(UART_USART1, rx, 2u, on_byte);
    CHECK(USART1->CR1 & CR1_RXNE_IRQ);
    CHECK(NVIC_GetPriority(UART_USART1_IRQN) == 2u);
    CHECK(uart_getc(USART1) == -1);

    interrupt('a');
    interrupt('b');
    CHECK(calls == 2u);
    CHECK(uart_getc(USART1) == 'a');
    CHECK(uart_getc(USART1) == 'b');
    CHECK(uart_getc(USART1) == -1);
    CHECK(uart_rx_lost(USART1) == 0u);

    /* Full: the newest bytes are dropped and counted, nothing is overwritten. */
    for (uint8_t i = 0; i < 6u; i++) {
        interrupt((uint8_t)('0' + i));
    }
    CHECK(uart_rx_lost(USART1) == 2u);
    CHECK(calls == 6u);
    CHECK(uart_read(USART1, got, 4u) == FW_OK);
    CHECK(got[0] == '0' && got[1] == '1' && got[2] == '2' && got[3] == '3');
    CHECK(uart_read(USART1, got, 1u) == FW_ERR_TIMEOUT);

    /* Many times round the ring. */
    for (uint32_t i = 0; i < 1000u; i++) {
        interrupt((uint8_t)i);
        interrupt((uint8_t)(i + 1u));
        CHECK(uart_getc(USART1) == (uint8_t)i);
        CHECK(uart_getc(USART1) == (uint8_t)(i + 1u));
    }

    /* A hardware overrun counts as a lost byte; the waiting byte is kept. */
    arrive('o', true);
    UART_USART1_ISR();
    quiet();
    CHECK(uart_rx_lost(USART1) == 3u);
    CHECK(uart_getc(USART1) == 'o');

    /* Starting again empties the buffer and the count; no handler this time. */
    interrupt('x');
    calls = 0;
    uart_rx_start(UART_USART1, rx, 1u);
    CHECK(uart_getc(USART1) == -1);
    CHECK(uart_rx_lost(USART1) == 0u);
    interrupt('y');
    CHECK(calls == 0u);
    CHECK(uart_getc(USART1) == 'y');

    uart_rx_stop(USART1);
    CHECK(!(USART1->CR1 & CR1_RXNE_IRQ));
    arrive('q', false);
    CHECK(uart_getc(USART1) == 'q');

    /* uart_init() goes back to polled reception too. */
    uart_rx_start(UART_USART1, rx, 1u);
    uart_init(UART_USART1, 9600u);
    arrive('r', false);
    CHECK(uart_getc(USART1) == 'r');
    return 0;
}
