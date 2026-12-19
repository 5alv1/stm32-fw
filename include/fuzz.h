/* fuzz.h - what a fuzzing harness can use (see docs/hal/fuzzing.md).
 *
 * A harness is a file in fuzz/ that defines the libFuzzer entry point, which
 * AFL++, honggfuzz and others understand too:
 *
 *   int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
 *   {
 *       parse(data, size);
 *       return 0;
 *   }
 *
 * The same harness runs rehosted (on the PC) and in place (on the board). */
#ifndef FW_FUZZ_H
#define FW_FUZZ_H

#include "fw.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
/* Optional: define it to set things up once, before the first input. */
int LLVMFuzzerInitialize(int *argc, char ***argv);

/* A property that must hold; breaking it counts as a crash. */
#define FUZZ_CHECK(cond)  \
    do {                  \
        if (!(cond)) {    \
            fuzz_fail();  \
        }                 \
    } while (0)

__attribute__((noreturn)) void fuzz_fail(void);

/* ---- Rehosted harnesses only (mark them "FUZZ_MODES: rehost") ---------- */
#ifdef FW_HOST_FUZZ
#include "dma.h"
#include "gpio.h"

/* Give the modelled peripherals what they will receive, and reset them. Call it
 * at the start of every input. Console, UART, SPI, I2C and ADC reads all take
 * from this one stream; when it runs out they time out. */
void fuzz_feed(const uint8_t *data, size_t size);
/* Bytes still in the stream. */
size_t fuzz_left(void);
/* Take up to `len` bytes from the stream; returns how many there were. */
size_t fuzz_take(void *dst, size_t len);
/* Level that pin_read() will see. */
void fuzz_pin_set(pin_t p, bool high);
/* Raise an interrupt the code under test has enabled. */
void fuzz_irq_gpio(unsigned line);
void fuzz_irq_timer(TIM_TypeDef *t);
/* A byte arrives on a port after uart_rx_start(): the next one of the stream is
 * buffered and the handler runs. Does nothing once the stream is used up. */
void fuzz_irq_uart(USART_TypeDef *u);
/* Ends a background I2C transfer (its callback runs now), or else plays one
 * bus transaction to the target (i2c_target_listen()): the next byte of the
 * stream chooses write (even) or read (odd), then the handler's buffers
 * take or give the data. */
void fuzz_irq_i2c(I2C_TypeDef *i2c);
/* Run the dma_on_event() handler of a route whose transfer has data. */
void fuzz_irq_dma(uint32_t route);
#endif

#endif
