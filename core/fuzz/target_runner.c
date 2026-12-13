/* target_runner.c - runs a harness in place, on the board. It replaces the
 * application: './fw fuzz run <name> --target' builds, flashes and feeds it.
 *
 * Protocol on the console UART, which any tool can speak:
 *   host -> board   'F' 'Z' <length, 2 bytes little endian> <input>
 *   board -> host   0x06 'R' ready | 0x06 'K' survived | 0x06 'C' crashed
 *                   (then it resets) | 0x06 'L' input too long
 * A hang shows up as no answer. */
#include "clock.h"
#include "console.h"
#include "fuzz.h"
#include "fw_time.h"
#include "gpio.h"

#ifndef CFG_FUZZ_MAX_INPUT
#define CFG_FUZZ_MAX_INPUT 512u
#endif

__attribute__((weak)) int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;
    return 0;
}

static void reply(char what)
{
    console_putc(0x06);
    console_putc(what);
}

void fuzz_fail(void)
{
    __disable_irq();
    reply('C');
    for (volatile uint32_t n = 100000u; n; n--) { /* let the bytes leave */
    }
    NVIC_SystemReset();
}

/* Every fault is a finding. */
void HardFault_Handler(void)
{
    fuzz_fail();
}

/* -fstack-protector: a smashed stack is reported like any other crash. */
uintptr_t __stack_chk_guard = 0x5CA1AB1Eu;

void __stack_chk_fail(void);
void __stack_chk_fail(void)
{
    fuzz_fail();
}

/* Next byte, or -1 after `timeout_ms` without one (0 waits for ever). */
static int next_byte(uint32_t timeout_ms)
{
    uint32_t start = millis();
    for (;;) {
        int c = console_getc();
        if (c >= 0) {
            return c;
        }
        if (timeout_ms && millis() - start >= timeout_ms) {
            return -1;
        }
    }
}

int main(void)
{
    static uint8_t input[CFG_FUZZ_MAX_INPUT];

    board_early_init();
    clock_init();
    pins_init();
    time_init();
    console_init();
    __enable_irq();
    (void)LLVMFuzzerInitialize(NULL, NULL);
    reply('R');

    for (;;) {
        if (next_byte(0) != 'F' || next_byte(500u) != 'Z') {
            continue;
        }
        int lo = next_byte(500u);
        int hi = next_byte(500u);
        if (lo < 0 || hi < 0) {
            continue;
        }
        uint32_t len = (uint32_t)lo | ((uint32_t)hi << 8);
        if (len > CFG_FUZZ_MAX_INPUT) {
            reply('L');
            continue;
        }
        uint32_t got = 0;
        for (int c; got < len && (c = next_byte(500u)) >= 0; got++) {
            input[got] = (uint8_t)c;
        }
        if (got == len) {
            (void)LLVMFuzzerTestOneInput(input, len);
            reply('K');
        }
    }
}
