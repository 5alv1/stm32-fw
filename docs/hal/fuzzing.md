# Fuzzing

Header: `fuzz.h`. A **harness** is a file in `fuzz/` that feeds one input to the
code under test. It uses the libFuzzer entry point, which AFL++ and honggfuzz
understand too:

```c
#include "fuzz.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    parse_packet(data, size);
    return 0;
}
```

```sh
./fw fuzz new packet        # write fuzz/packet.c
./fw fuzz list              # harnesses of the project and its libraries
./fw fuzz run packet        # rehosted, on the PC
./fw fuzz run packet --target     # in place, on the board
./fw fuzz build             # build everything, without running
```

## Writing code that can be fuzzed

A harness cannot link `app/nonsecure/main.c`, which has its own `main`. Put the logic you
want to test (parsers, protocols, state machines) in other files, and name them
in the harness's first comment:

```c
/* FUZZ_SRCS:  app/nonsecure/packet.c app/nonsecure/crc.c
 * FUZZ_MODES: rehost target
 */
```

| Line | Meaning |
|---|---|
| `FUZZ_SRCS` | Source files under test, from the repository root |
| `FUZZ_MODES` | `rehost`, `target` or both (the default) |

Library sources are always linked. State the code keeps in static variables
survives from one input to the next: reset it at the start of the harness.

## Rehosted

The harness and the code are built for the PC with AddressSanitizer and
UndefinedBehaviorSanitizer, and the drivers are replaced by models:

| Driver call | On the PC |
|---|---|
| console, UART, SPI, I2C, ADC reads | take bytes from the fuzz input |
| reads when the input is used up | time out (I2C writes get `FW_ERR_NACK`) |
| writes | discarded, but the buffer is checked |
| `pin_read` | the level set with `fuzz_pin_set` |
| interrupts | raised by the harness |
| `millis`, `delay_ms` | a virtual clock, nothing sleeps |

```c
void fuzz_feed(const uint8_t *data, size_t size);   /* first thing in every input */
size_t fuzz_take(void *dst, size_t len);
size_t fuzz_left(void);
void fuzz_pin_set(pin_t p, bool high);
void fuzz_irq_gpio(unsigned line);
void fuzz_irq_timer(TIM_TypeDef *t);
void fuzz_irq_uart(USART_TypeDef *u);              /* after uart_rx_start */
void fuzz_irq_dma(uint32_t route);                 /* after dma_on_event */
void fuzz_irq_i2c(I2C_TypeDef *i2c);               /* ends a background transfer, or a target transaction */
```

These exist only here, so mark a harness that uses them `FUZZ_MODES: rehost`.
Code that accesses registers directly is not modelled. Pointers and `long`
are 64-bit on the PC, so a bug that depends on 32-bit sizes may only show on the
board.

### Engines

With a compiler that has libFuzzer (`clang`), `run` uses it. Set `FW_FUZZ_CC` to
use `afl-clang-fast` or `hfuzz-clang` instead. Arguments after `--` go to the
engine:

```sh
./fw fuzz run packet -- -max_len=256 -jobs=4
./fw set FW_FUZZ_CC=afl-clang-fast
```

Without libFuzzer, a small built-in driver runs random mutations (100000 by
default). It has **no coverage feedback**, so it only finds shallow bugs.

## In place

The harness is built as the board's application and receives inputs over the
console UART. `run --target` flashes it, then sends mutated inputs. Faults,
`FUZZ_CHECK` failures and smashed stacks reset the board and count as crashes;
no answer counts as a hang, and the board then needs `./fw reset`.

This is black-box fuzzing: no coverage, no sanitizers, and a few dozen inputs a
second at best. Use it to confirm rehosted findings and for what only the real
chip does. Inputs are limited to `CFG_FUZZ_MAX_INPUT` (512 bytes). TrustZone
builds are not supported.

To drive the board from **your own fuzzer**, run one input at a time; the exit
status is 1 for a crash or a hang:

```sh
./fw fuzz run packet --target            # once, to build and flash
./fw fuzz repro packet --target input.bin
```

Or speak the protocol yourself, at the console's baud rate:

| Direction | Bytes |
|---|---|
| to the board | `F` `Z`, length (2 bytes, little endian), input |
| from the board | `0x06` then `R` ready, `K` survived, `C` crashed, `L` too long |

## Files

| Path | Holds |
|---|---|
| `fuzz/<name>.c` | Harnesses |
| `fuzz/corpus/<name>/` | Seed inputs you write; commit them |
| `fuzz/crashes/<name>/` | Findings (git-ignored) |
| `build/fuzz/` | Binaries and the working corpus |

## Useful macros

| Macro | Does |
|---|---|
| `FUZZ_CHECK(cond)` | Counts as a crash if `cond` is false, on the PC and on the board |
| `FW_HOST_FUZZ` | Defined only in rehosted builds |
| `CFG_FUZZ_MAX_INPUT` | Largest input on the board |

```c
int n = decode(data, size, out, sizeof out);
FUZZ_CHECK(n <= (int)sizeof out);
```
