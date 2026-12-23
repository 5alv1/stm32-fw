# stm32-fw

A small, vendor-neutral firmware template and build system for STM32, made for
Linux and for working on remote machines. There's no STM32CubeIDE, no CubeMX
and no HAL: you get ARM's CMSIS core headers, ST's register headers, a Makefile,
and a `./fw` command for building, flashing, debugging and the serial console.

**About the name:** `fw` is short for *firmware*. It is the name of the
command-line tool, and it also prefixes what belongs to the template: settings
(`FW_BOARD`), macros (`FW_ARRAY_LEN`) and headers (`fw.h`).

You configure it with plain C macros. Clock dividers, baud-rate registers and
memory maps are worked out **at compile time**, and an impossible combination
stops the build with a readable message, so the board never boots wrong:

```
chip/stm32f0/chip.h:50: error: static assertion failed: STM32F0 runs at 48 MHz at most
```

| Board | Chip | Core | Status |
|---|---|---|---|
| `nucleo_f030r8` | STM32F030R8 | Cortex-M0 | full (clock, GPIO, console) |
| `nucleo_l552ze_q` | STM32L552ZE | Cortex-M33 | full, **plus TrustZone** (`--tz`) |
| `nucleo_g564re` | STM32G564RE | Cortex-M33 | HSI 64 MHz by default, up to 280 MHz via PLL1, **plus TrustZone** (`--tz`) |
| `nucleo_f401re` | STM32F401RE | Cortex-M4F | example port |
| `nucleo_g071rb` | STM32G071RB | Cortex-M0+ | example port |

All five build without warnings and are checked at the binary level (vector
tables, TrustZone veneers, memory layout). The F030R8 and the L552 (TrustZone)
have run on hardware; the other three have not. See "Verification status"
below.

---

## Quick start

```sh
# 1. Tools (Debian/Ubuntu names; see "Requirements" for others)
sudo apt install make python3 git gcc-arm-none-eabi openocd gdb-multiarch
sudo cp tools/udev/60-stm32-fw.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger
sudo usermod -aG dialout $USER          # serial console; log out and back in

# 2. Setup: .venv (requirements.txt), and CMSIS core + the current board's device
#    headers from GitHub (pick the board first: ./fw use <board>; --all fetches every family)
./fw vendor

# 3. Pick a board (stored in fw.env), then build, flash, watch
./fw use nucleo_f030r8
./fw flash
./fw monitor                             # Ctrl-] quits
```

`./fw doctor` checks every one of these steps and prints the fix for anything
missing.

The example application blinks the user LED, prints a banner with the board name
and clock speed on the ST-LINK virtual COM port, and echoes whatever you type.

---

## The `fw` command

`fw` is a single Python file that uses only the standard library. It calls the
Makefile for builds and wraps the probe tools for everything else.

| Command | What it does |
|---|---|
| `fw use <board> [--tz] [-t gcc\|clang] [-p probe]` | Set defaults in `fw.env`, refresh VS Code files |
| `fw build [--release]` | Build every image for the board (`-O2` with `--release`) |
| `fw flash [--no-build]` | Build, then program the board |
| `fw debug [--load]` | Start a GDB server and attach your debugger to it |
| `fw gdbserver` | Run only the GDB server, in the foreground |
| `fw monitor [--port P] [--baud B]` | Serial console; finds the ST-LINK port on its own |
| `fw size [-A]` | Image sizes (`-A`: per section) |
| `fw erase`, `fw reset` | Mass-erase / reset the target |
| `fw boards` | List boards (`TZ` = TrustZone-capable) |
| `fw new-board <name> [--from <board>]` | Copy a board as a starting point |
| `fw vendor [--all]` | Fetch CMSIS + device headers for the current board's family (or for every family) |
| `fw provision-tz [--yes]` | STM32L5/G5: enable TrustZone in the option bytes (dry run without `--yes`) |
| `fw compdb [--all]`, `fw vscode` | Regenerate `compile_commands.json` (current board; `--all` for every board) / `.vscode/launch.json` |
| `fw doctor` | Check tools, debugger, udev rules, groups, serial port |

Any option can be passed per command (`./fw build -b nucleo_g564re`) without
changing `fw.env`.

### Settings

Settings are resolved in this order: command-line flag, then environment
variable, then `fw.env`, then the default.

| Variable | Default | Meaning |
|---|---|---|
| `FW_BOARD` | `nucleo_f030r8` | board directory under `boards/` |
| `FW_TZ` | `0` | `1` = TrustZone build (secure + non-secure images) |
| `FW_TOOLCHAIN` | `gcc` | `gcc` (arm-none-eabi) or `clang` (clang + lld; links no compiler runtime, so 64-bit division, and on Cortex-M0 64-bit multiplication, need gcc) |
| `FW_PROBE` | `openocd` | `openocd`, `stlink` (stlink-tools), `probe-rs` |
| `FW_GDB` | `gdb-multiarch` (macOS: `arm-none-eabi-gdb`) | debugger executable (see below) |
| `FW_GDB_FLAGS` | `-q` | extra debugger arguments |
| `FW_GDB_PORT` | `3333` | GDB server port |
| `FW_GDB_LISTEN` | `localhost` | `0.0.0.0` lets other machines attach |
| `FW_GDB_REMOTE` | (empty) | `host:port` of a GDB server elsewhere; `fw debug` then starts none |
| `FW_OPENOCD` | `openocd` | OpenOCD executable (name or path). The G5 needs ST's fork (`target/stm32g5x.cfg`): build it, point this at it and set `FW_OPENOCD_INTERFACE=interface/stlink-dap.cfg` |
| `FW_OPENOCD_INTERFACE` | `interface/stlink.cfg` | OpenOCD adapter config |
| `FW_PORT`, `FW_BAUD` | auto, `115200` | serial console |
| `FW_DOCS_HOST` | `127.0.0.1` | address `fw docs serve` binds; `0.0.0.0` lets other machines read |
| `FW_DOCS_PORT` | `8000` | port of the docs server |
| `FW_FUZZ_CC` | `clang` | host compiler for rehosted fuzzing |
| `FW_DOCS_PASSWORD_HASH` | (empty) | written by `fw docs password`, not by `fw set` |
| `ARM_GCC_PREFIX` | `arm-none-eabi-` | e.g. `/opt/arm-gnu/bin/arm-none-eabi-` |
| `VENDOR_DIR` | `vendor` | share one header checkout between projects |

### Choosing a debugger

`fw` assumes a debugger that takes GDB's commands and arguments. It starts it like this:

```
$FW_GDB $FW_GDB_FLAGS <first image>.elf -x build/<board>/fw-debug.gdb
```

`fw-debug.gdb` is generated for each session and holds only plain GDB commands:
loading the non-secure symbols with TrustZone, `target extended-remote`, a reset,
an optional `load`, and `break main`. So any GDB front end works:

```sh
FW_GDB=gdb ./fw debug                            # host-only gdb (Fedora, Arch with arm support)
FW_GDB=arm-none-eabi-gdb ./fw debug              # Arm GNU Toolchain
FW_GDB=pwndbg ./fw debug
FW_GDB=gdb FW_GDB_FLAGS="-q -x ~/.gef.py" ./fw debug
```

Put the setting in `fw.env` to make it permanent. `fw doctor` checks that your
debugger understands Arm targets; Ubuntu's plain `gdb` doesn't. VS Code's
launch configurations use the same `FW_GDB` / `FW_GDB_FLAGS`.

### Working on a remote machine

Everything runs over SSH: there's no GUI and nothing to install from ST.

- **Probe plugged into the remote machine:** run `./fw flash`, `./fw debug` and
  `./fw monitor` there, as usual.
- **Building remotely, probe on your laptop:** on the laptop run
  `FW_GDB_LISTEN=0.0.0.0 ./fw gdbserver`. On the remote machine run
  `FW_GDB_REMOTE=laptop:3333 ./fw debug --load`. Or forward the port with
  `ssh -R 3333:localhost:3333 remote` and use `FW_GDB_REMOTE=localhost:3333`.

---

## VS Code

Open the folder and install the recommended extensions when asked:
**clangd** (IntelliSense) and **Cortex-Debug** (debugging). Then:

- **IntelliSense follows the selected board.** The `fw: setup IntelliSense`
  task runs when the folder opens; VS Code asks once to allow automatic tasks.
  It fetches the headers of the current board's family and writes
  `compile_commands.json`, which holds the exact compiler flags of the files
  that board (and its TrustZone variant and test programs) compiles. Other
  boards' and families' files are not part of it, and their headers are not
  needed. `./fw use <board>` rewrites it; if the new board's family has no
  headers yet it tells you to run `./fw vendor`. Inactive code (say, the
  USART v1 driver on a v2 chip) shows greyed out, not as errors.
- **Tasks** (`Ctrl+Shift+B` builds; *Terminal → Run Task* for the rest):
  build, flash, monitor, gdbserver, size, clean, doctor, and
  **select board**, which offers a board and TrustZone picker.
- **Debug** (F5): `.vscode/launch.json` is generated for the current board by
  `./fw use` / `./fw vscode`. It holds three configurations: launch with
  OpenOCD, attach with OpenOCD, and attach to any `./fw gdbserver` (any probe,
  any host). With TrustZone it loads and shows both images' symbols.

clangd is the engine this template was checked against: every `.c` and `.h`
file passes `clangd --check` with zero diagnostics, with both the GCC and
the clang compile database. `settings.json` turns Microsoft's C/C++ engine off
so the two don't fight. Remove that line if you prefer Microsoft's engine
(`c_cpp_properties.json` already points it at the same database).

---

## Drivers

A small HAL in this repo's own style. There are no handle structs: the CMSIS
register pointer is the handle, and `*_init` macros take an instance name from
`chip.h` (`SPI_SPI1`, `TIM_TIM3`, ...) so dividers and timings are computed and
checked by the compiler.

The full reference, with types and examples, is in [`docs/hal/`](docs/hal/index.md)
(`./fw docs build` for HTML).

| Header | API | Notes |
|---|---|---|
| `gpio.h` | `gpio_config`, `pin_write/read/toggle` | pins come from `BOARD_PINS` |
| `gpio_irq.h` | `gpio_irq_enable/disable`, optional handler argument, or your `gpio_irq_handler(line)` | the driver owns the `EXTI*_IRQHandler` vectors |
| `dma.h` | `uart_write_dma`, `spi_transfer_dma`, `adc_start_dma`, ... | background transfers |
| `flash.h` | `flash_erase`, `flash_write`, `flash_read` | storage area at the end of flash |
| `power.h` | `pwr_sleep`, `pwr_stop`, `pwr_standby` | timed wake-up with `rtc.h` |
| `uart.h` | `uart_init`, `uart_write`, `uart_read`, `uart_getc`, `uart_rx_start` | polled, or interrupt-buffered receive; `console.h` stays the debug UART |
| `spi.h` | `spi_init`, `spi_transfer` | controller, 8-bit, you drive chip select |
| `i2c.h` | `i2c_init`, `i2c_write`, `i2c_read`, `i2c_write_read` | controller, 7-bit, up to 400 kHz |
| `timer.h` | `timer_start`, `timer_stop`, `timer_ack`, `pwm_init`, `pwm_set` | optional handler argument, or define `TIM_TIMx_ISR` |
| `adc.h` | `adc_init`, `adc_read` | single conversion, 12 bit |
| `wdg.h` | `wdg_start`, `wdg_feed` | independent watchdog |
| `crc.h` | `crc32` | the CRC-32 of zlib and Ethernet |
| `rng.h` | `rng_init`, `rng_read` | random numbers; L552 and G564 |
| `dac.h` | `dac_init`, `dac_write` | analog output; L552, G564 and G071 |
| `hash.h` | `hash_init`, `sha256`, `hmac_sha256` | on the hash unit; L552 and G564 |
| `aes.h` | `aes_init`, `aes_gcm_encrypt/decrypt`, `aes_ctr` | AES-GCM and CTR; G564, not yet run on a board |
| `rtc.h` | `rtc_init`, `rtc_set/get`, `rtc_wake_after` | calendar, wake-up from Stop and Standby |
| `usb.h` | `usb_init`, `usb_write`, `usb_read` | any full-speed USB device: you give descriptors and callbacks ([docs](docs/hal/usb-device.md)); L552, G564 and F401, tested on the L552 only |
| `usb_serial.h` | `usb_serial_init`, `usb_serial_write/read/getc` | serial port over USB, written on `usb.h` |

```c
spi_init(SPI_SPI1, 1000000u, 0);          /* at most 1 MHz, mode 0 */
if (spi_transfer(SPI1, tx, rx, sizeof tx) != FW_OK) { /* timed out */ }
```

`gpio_irq_enable` and `timer_start` take an optional last argument, the function
to call, so a handler can be named for what it does:

```c
static void on_button(unsigned line) { /* ... */ }
static void control_loop(void) { /* ... */ }

gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 2u, on_button);
timer_start(TIM_TIM3, 1000u, 2u, control_loop);   /* no timer_ack() needed */
```

Without it, define `gpio_irq_handler(line)` or `TIM_TIMx_ISR` (which calls
`timer_ack`) as before. On one timer use one style: a defined `TIM_TIMx_ISR`
takes the vector and the handler argument is never called.

Blocking calls return `enum fw_status` and give up after `CFG_IO_TIMEOUT_MS`;
they need `time_init()`. Add each signal to `BOARD_PINS` with the AF number from
the datasheet. With TrustZone, list any interrupt the non-secure image handles
in `CFG_TZ_NS_IRQS` (config.h); the build checks most calls (see
[TrustZone](docs/hal/trustzone.md)).

`chip.h` lists only common instances (for example `SPI1/2`, `I2C1/2`, `ADC1`).
To use another, add its `_REG` / `_CLK_ENABLE()` / `_CLK_HZ` lines.

Written but **never run on a chip** (see "To test on hardware" below):
interrupt-driven SPI and I2C transfers, I2C DMA, SPI and I2C target mode, I2S,
RTC alarms by date, DAC triggers and DMA.

Not implemented: CAN, USB host.

`tests/hal_smoke.c` checks that every call compiles and links on every board,
and `tests/host/` checks driver logic on the PC. What has run on a chip is listed
in "Verification status".

---

## Libraries

A library is a git repository that follows the template:

```
include/<name>.h  the API: every function the library exposes
src/              sources (all compiled into the application)
example/main.c    example and build test
docs/             documentation, see "Documentation"
fw.libs           libraries it needs, if any
fw.boards         boards it needs, if only some will do
fw.worlds         TrustZone worlds it can be built for (default: nonsecure)
```

### Using one

```sh
./fw lib add git@example.com:me/ssd1306.git --ref v1.0   # --ref: tag, branch or commit
./fw build
```

This writes a line to `fw.libs` and checks the repository out into
`libs/ssd1306/`, along with everything it needs. Only what a project uses is
checked out (`include/`, `src/`, `docs/`, `fuzz/` and the top-level files):
`example/`, tests and anything else the repository holds stay in its `.git`.
Commit `fw.libs`; `libs/` is git-ignored. On another machine, or after `fw.libs` changes, run
`./fw lib sync`. The build never uses the network and stops if `fw.libs` and the
checkouts disagree. Access is whatever your `git` can already do (SSH keys,
credential helper).

```
# fw.libs: <name> <git url> [<tag, branch or commit>] [world=secure|nonsecure|both]
ssd1306  git@example.com:me/ssd1306.git  v1.0
```

Without `--ref`, `lib add` pins the commit it fetched. A branch name follows the
branch at each `lib sync`. If two libraries need different versions of a third,
the build asks you to choose with a line in your own `fw.libs`.

A ref that is a full commit id needs no network once it is checked out. Git
submodules of a library are fetched by `lib sync` too. If a library's own
`fw.libs` asks for another version of something your `fw.libs` lists, yours wins
and `lib sync` warns.

Library code runs on your board like your own, so add only repositories you
trust, including the ones they pull in.

### Writing one

```sh
./fw lib new ../ssd1306 --remote git@example.com:me/ssd1306.git
./fw lib check ../ssd1306        # builds example/main.c on every board
cd ../ssd1306 && git add -A && git commit -m 'New library' && git push -u origin HEAD
```

`new` creates a working skeleton and runs `git init`; it pushes nothing. To fix
a library from inside a project, edit `libs/<name>/`, which is a normal clone:
commit, push, then update the ref in `fw.libs`. Local commits stay in place
while `fw.libs` asks for the same ref, and `lib sync` refuses to switch a
checkout that has uncommitted or unpushed work to another one.

- If the library only works on some boards (a part soldered on, a particular
  wiring), name them in `fw.boards`, one per line:

  ```
  # fw.boards
  nucleo_l552ze_q
  nucleo_g564re
  ```

  A build for any other board stops and says which are needed, also when the
  library is pulled in by another one. `lib add` warns, `lib list` shows the
  limit, and `lib check` builds only the listed boards.
- `include/<name>.h` is where a user looks to see what the library offers. It
  declares every exposed function, directly or through headers it includes.
  `lib check` fails on any other global function: declare it there, make it
  `static`, or, if only the library's own files share it, declare it in a header
  under `src/`.
- Use the driver headers, not registers, so it works on every chip.
- Name settings `CFG_<LIB>_*` and give defaults in the public header.
- Header names must not clash with the template's (`include/`, `chip/`, `boards/`,
  `drivers/`, `app/`, the CMSIS headers) or another library's.
- With TrustZone, a library goes into the non-secure image unless it says
  otherwise: see "Libraries and TrustZone" below.

### Libraries and TrustZone

With TrustZone (`TZ=1`) there are two images, and a library can go into either.
Two files decide it:

- **The library** says which worlds it is written for, in `fw.worlds` (`nonsecure`
  and/or `secure`, one per line; no file means `nonsecure`). Say `secure` only if
  the code works there: it runs from the secure image's own flash and RAM, which
  are small, and it handles the interrupts it enables as the secure image does
  (they are secure unless listed, see [TrustZone](docs/hal/trustzone.md)). It
  can use any peripheral, but peripherals reset to non-secure, so the
  non-secure image can use the same ones unless you list them in
  `CFG_TZ_S_PERIPHS` (see [TrustZone](docs/hal/trustzone.md)). It cannot call
  into the non-secure image except through a function pointer it was given. A library with the secure world only is a secure-side service: the
  non-secure application reaches it through your own `cmse_nonsecure_entry`
  functions in `app/secure/nsc.c`, which must check every pointer a non-secure
  caller passes (`cmse_check_address_range`).
- **The project** says where it goes, with `world=` on the line in `fw.libs`
  (`./fw lib add <url> --world secure`): `nonsecure`, `secure` or `both`. Without
  it, a library goes into the non-secure image if it lists that, and into the
  secure one if that is all it lists. With `both`, the code is built twice and
  each world has its own copy of the library's variables.

```
# fw.libs
ssd1306  git@example.com:me/ssd1306.git  v1.0
vault    git@example.com:me/vault.git    v0.3  world=secure
```

A library another one needs is built for the worlds of the one that needs it,
unless its own line (in the other library's `fw.libs`) has a `world=`. The build
stops, and names the file, when a world is asked for that the library does not
list, and when a library for the secure world only is built without TrustZone
(`TZ=0`, or a board without it). `fw lib list` shows the worlds of the ones that
are not non-secure only. `lib check` builds a library once per world it lists,
on every TrustZone board. `example/main.c` is the non-secure application of
the non-secure build; in the secure build `example/secure.c` is the secure
image's main (without it, the template's `app/secure`) and the non-secure side
is the template's `app/nonsecure`.

---

## Fuzzing

The tooling knows about fuzzing: a harness in `fuzz/` (or in a library's `fuzz/`)
with the libFuzzer entry point runs **rehosted** on your PC, with the drivers
modelled, or **in place** on the board.

```sh
./fw fuzz list
./fw fuzz run example_parser                 # rehosted
./fw fuzz run example_parser --target        # flashes the board and feeds it
./fw fuzz repro example_parser crash-file    # exit status 1 if it still crashes
```

`clang` gives libFuzzer (`apt install clang`); without it a basic built-in driver
is used. Details, the protocol and how to plug in another fuzzer are in
[`docs/hal/fuzzing.md`](docs/hal/fuzzing.md).

---

## Documentation

Projects and libraries document themselves the same way: Markdown in `docs/`,
exported to HTML in `docs/html/` (git-ignored).

```sh
./fw docs new                    # write docs/index.md for this project
./fw docs build                  # export; open docs/html/index.html
./fw docs build ../ssd1306       # a library on its own
./fw docs serve                  # build, then serve in the background
./fw docs stop
```

The server listens on `127.0.0.1:8000` only. Over SSH, forward the port
(`ssh -L 8000:localhost:8000 user@host`) and open <http://localhost:8000>. To
change the address or port, `set` writes it to `fw.env`; run `serve` again to
apply it:

```sh
./fw set FW_DOCS_HOST=0.0.0.0    # anyone on the network can read the docs
./fw set FW_DOCS_HOST=           # back to the default
./fw set                         # list every setting and where it comes from
```

To ask visitors for a password:

```sh
./fw docs password               # prompts twice; restarts a running server
./fw docs password --clear       # no password again
```

The browser asks for a user name too; anything goes. `fw.env` keeps only a
salted hash. The password applies on every address, localhost included. It
travels **unencrypted** (plain HTTP), so it keeps casual visitors out but not
someone who can watch the network. Across a network you don't trust, keep the
default address and use the SSH tunnel.

```
docs/index.md     start page (required): your project's, never overwritten
docs/hal/         reference for the template's drivers; keep it next to your pages
docs/*.md         more pages; link them as [text](page.md). Images can sit here too.
docs/API.md       libraries only: generated from include/<name>.h, don't edit
```

A project's export also contains the documentation of every library in
`fw.libs`, dependencies included, under `docs/html/libs/<name>/`.

**The API reference** comes from the public header: the comment at its top is
the introduction, and the comment above a function, macro, type or `CFG_` setting
documents it. A blank line between a comment and a declaration detaches them.
`lib new` writes the skeleton, `docs build <library>` refreshes `API.md`, and
`lib check` fails if it is out of date, so it stays readable on the git host.

The export is CommonMark plus tables, made with `markdown-it-py`; raw HTML is
shown as text. The package lives in `.venv/` (git-ignored), which `./fw vendor`
creates from `requirements.txt` (on Debian/Ubuntu: `apt install python3-venv`).

---

## Layout

```
fw                     command-line tool (Python, stdlib only)
Makefile               build engine; './fw' drives it, plain 'make' works too
mk/toolchain-*.mk      gcc / clang specifics
app/config.h           your settings, shared by both images
app/nonsecure/         your application: the whole firmware without TrustZone,
                       the non-secure image with it
app/secure/            TrustZone secure image (main.c, nsc.c entry points)
boards/<name>/         what the PCB has: board.mk (chip, memory, debug target)
                       and board.h (crystal, default clock, console, BOARD_PINS)
chip/<family>/         what the chip family is: chip.h (clock-tree math, limits,
                       clock-enable table, UART table), rcc.c, tz.c
drivers/               peripheral drivers grouped by IP *version*, not family
tests/                 driver smoke test (build only)
fuzz/                  fuzzing harnesses, seeds and findings
include/               public headers (fw.h is the one to include)
core/                  startup, linker script template, SysTick, runtime helpers
tools/                 vector-table generator, vendor fetch, hex rebase, udev rules
vendor/                fetched headers (git-ignored)
fw.libs, libs/         library list, and their checkouts (git-ignored)
docs/                  your project's documentation ('./fw docs new')
requirements.txt       Python packages for the tools, installed in .venv/
build/<board>/         output: .elf .hex .bin .map (git-ignored)
```

### How configuration flows

```
config.h  (app wants)    CFG_SYSCLK_HZ, CFG_CONSOLE_BAUD, CFG_IRQ_PRIO_*
board.h   (PCB has)      BOARD_HSE_HZ, BOARD_CONSOLE, BOARD_PINS(X)
chip.h    (chip can)     PLL M/N/P/R, bus dividers, flash wait states,
                         SYSCLK_HZ, APB1_HZ, ... + _Static_assert limits
             │
             ▼
rcc.c, gpio, console     write registers with those constants
```

You can override any `CFG_` value for a single build without editing files:
`make BOARD=nucleo_f030r8 EXTRA_CFLAGS=-DCFG_SYSCLK_HZ=32000000u`.

### The pin table

Each board declares its pins once, as an X-macro table:

```c
/*        name    port pin mode otype pull  speed af world */
#define BOARD_PINS(X)                                  \
    X(LED,    A, 5,  OUT, PP, NONE, LOW,  0, NS)       \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 1, NS)
```

That table produces the constants `PIN_LED` and `PIN_CON_TX`, and a
`pins_init()` that configures the alternate-function ones (console, USB, buses).
Inputs and outputs such as LEDs and buttons are only named: call `gpio_config()`
for them. With TrustZone, the `world` column also
decides which image owns each pin, and the secure image releases the `NS` pins
to the non-secure world. Use `pin_write()`, `pin_read()` and `pin_toggle()` in
code.

### What is generated at build time

- **Vector table** (`build/<board>/<image>/vectors.c`). `tools/gen_vectors.py`
  reads the `IRQn_Type` enum in the CMSIS device header. Every handler is a
  weak alias of `Default_Handler`, so defining `USART2_IRQHandler` anywhere
  replaces it. If an unhandled IRQ fires, `fw_unhandled_irq` tells you which
  one (inspect it in the debugger).
- **Linker script** (`core/link.ld.in`, run through the C preprocessor). It
  gets the memory origins and sizes from `board.mk`; with TrustZone it also
  gets the secure/non-secure split.

---

## TrustZone (STM32L5, STM32G5)

Works the same on `nucleo_l552ze_q` and `nucleo_g564re`; the chip-specific
parts are `chip/stm32l5/tz.c` and `chip/stm32g5/tz.c`, the shared SAU /
non-secure-jump code is `core/tz_m33.c`.

```sh
./fw use nucleo_l552ze_q --tz      # or nucleo_g564re
./fw build                 # build/…/secure.elf, nonsecure.elf, secure_nsc.o
./fw provision-tz          # dry run: shows the option-byte changes
./fw provision-tz --yes    # once per board: TZEN=1 + flash watermarks
./fw flash                 # programs both images
```

- **Memory split.** `boards/<board>/board.mk` sets `TZ_S_FLASH`,
  `TZ_NSC` and `TZ_S_RAM`. Defaults: 64 KB secure flash, whose last 4 KB is the
  non-secure-callable (NSC) region, and 64 KB secure RAM (L5) or all of SRAM1,
  32 KB (G5; its SRAM2/3 are non-secure). Flash pages are 2 KB on L5 and 8 KB
  on G5, so `TZ_S_FLASH` must be a multiple of that. The linker scripts,
  the SAU regions, the SRAM block security (GTZC MPCBB) and the flash
  watermarks are all derived from these three numbers, so they can't disagree.
- **Calling into the secure world.** Declare a function in
  `include/nsc_api.h` and define it in `app/secure/nsc.c` with
  `__attribute__((cmse_nonsecure_entry))`. Linking the secure image writes
  `secure_nsc.o`, which holds only the gateway addresses; the non-secure image
  links against it and calls the function normally. Treat every pointer the
  non-secure side passes in as hostile: check it with
  `cmse_check_address_range()`.
- **Secure LED.** The L5 board has a spare LED (`BOARD_SECURE_LED`) that only
  the secure world drives. The G564RE Nucleo has a single user LED, so there
  `s_led_toggle()` only counts calls.
- **Pins and interrupts.** Mark pins `S` or `NS` in `BOARD_PINS` (`pins_init()`
  configures the AF ones). For a pin only handed over, list
  it in `CFG_TZ_NS_PINS` (config.h): `#define CFG_TZ_NS_PINS(X) X(B, 8)`. List the
  interrupts the non-secure image handles in `CFG_TZ_NS_IRQS` (config.h), or in
  `BOARD_TZ_NS_IRQS` (board.h) for the board's own.
- **Secure peripherals.** Peripherals reset to non-secure. List the ones only the
  secure image may use, by driver stem, in `CFG_TZ_S_PERIPHS` (config.h) or
  `BOARD_TZ_S_PERIPHS` (board.h): `X(UART_USART2) X(PERIPH_RNG)`. The secure image
  sets their TZSC bits, and the non-secure build refuses to initialise one. Their
  pins, interrupt and DMA stay yours to keep secure: see
  [TrustZone](docs/hal/trustzone.md).
- **Factory data.** The non-secure image can read the unique ID, flash size,
  package and ADC calibration values (256 bytes, `CHIP_TZ_NS_FACTORY_BASE` in
  `chip.h`). The OTP area and the system bootloader stay secure.
- **Faults.** `SecureFault_Handler` records `SAU->SFSR` / `SFAR` in
  `tz_fault_sfsr` / `tz_fault_sfar`, so you can read them in the debugger.
- **Going back.** On the L5, setting `TZEN=0` again requires an RDP regression,
  which erases the whole flash. The G5 allows it while the product state is
  Open. `fw provision-tz` says which applies before doing anything.
- **Flashing.** Programmers write flash through its non-secure alias, so the
  build also emits `secure_phys.hex`: the secure image shifted from 0x0C000000
  to 0x08000000, with identical bytes.

---

## Adding a board

```sh
./fw new-board my_board --from nucleo_f030r8
```

1. In `board.mk`: set `CHIP_FAMILY`, `DEVICE_DEFINE` and `DEVICE_HEADER` (look
   in `vendor/<repo>/Include/`), `CPU_FLAGS`, `FLASH_SIZE`/`RAM_SIZE`,
   `OPENOCD_TARGET` and `PROBERS_CHIP`.
2. In `board.h`: set the crystal, the default clock, `BOARD_CONSOLE` (an
   instance listed in the chip's `chip.h`) and the pin table. Take the
   alternate-function numbers from the datasheet's AF table, or from ST's
   machine-readable pin data: `STM32_open_pin_data` on GitHub for most
   families, and `Descriptors/pinout/*.json` in the `stm32*xx-dfp` repos for
   new ones like G5.
3. Run `./fw vendor && ./fw use my_board && ./fw build`.

## Adding a chip family

Create `chip/stm32xx/` with:

- `chip.mk`: `VENDOR_DEVICE_REPO` (`cmsis-device-xx`, or `stm32xxxx-dfp` for
  families ST ships only as DFPs: C5, G5, H7P), the sources, and the flash and
  RAM base addresses.
- `chip.h`: start from the closest existing family. It defines
  `FW_USART_VERSION`, `CHIP_RESET_HZ`, the clock derivation with its
  `_Static_assert` limits, `GPIO_CLK_ENABLE()` and the `UART_<INST>_*` table.
- `rcc.c`: `clock_init()`, which programs what `chip.h` derived.

The drivers usually need no change. GPIO "v2" (MODER/AFR) covers every family
except F1, and USART v1/v2 cover everything. The clock tree is the real work:
roughly 150 lines per RCC style.

---

## Requirements

| | Debian/Ubuntu | Arch | Fedora | macOS (Homebrew) |
|---|---|---|---|---|
| build | `make python3 git` | same | same | `make python git` (Xcode tools also work) |
| GCC toolchain | `gcc-arm-none-eabi` | `arm-none-eabi-gcc` | `arm-none-eabi-gcc-cs` | `arm-none-eabi-gcc` |
| or LLVM | `clang lld llvm` | same | same | `llvm lld` |
| probe | `openocd` / `stlink-tools` / [probe-rs](https://probe.rs) | same | same | `open-ocd` / `stlink` / probe-rs |
| debugger | `gdb-multiarch` | `gdb` | `gdb` | `arm-none-eabi-gdb` |
| IntelliSense | `clangd` | same | `clang-tools-extra` | `llvm` (has clangd) |

macOS: the serial console is `/dev/cu.usbmodem*` (found automatically), and
there are no udev rules or `dialout` group to set up. macOS support is new and
has not been run on a Mac yet; `tools/selfcheck.sh` may still hit BSD-tool
differences.

ST's newest families need recent probe tools. OpenOCD 0.12 handles F0 and
L5, including `stm32l4x trustzone`. Check that your OpenOCD or probe-rs knows
the STM32G5 before relying on `fw flash` for it.

## Tests

`make BOARD=<board> host-test` runs the programs in `tests/host/`: the board's
real drivers, built for the PC against its device header, with plain memory at
the peripherals' addresses. A test sets the flags the hardware would set and
checks what the driver does. This tests driver logic, not the hardware: it needs
a host C compiler, and says nothing about timing or real register behaviour.
`tools/selfcheck.sh` runs them for every board.

While editing, `tools/selfcheck.sh --quick` (or `--board <name>`, repeatable) runs only
the builds, smoke tests, host tests, vector tables and TrustZone code with the
first toolchain. It ends with `QUICK CHECKS PASSED`, never `ALL CHECKS PASSED`:
run the full script before you merge.

## Continuous integration

`.github/workflows/selfcheck.yml` runs `tools/selfcheck.sh` with both
toolchains and clangd on every push to `master` and on every pull request. It
fetches the latest CMSIS headers, so an upstream change can also turn it red.

## To test on hardware

These drivers were written against ST's HAL/LL sources and pass the build, host
and fuzz checks, but **no register of them has run on a chip**. Each list below
has wiring, steps and the expected result; the "unverified assumptions" at the
end of each file are what to suspect first when a test fails.

| Feature | Boards to use | Needs | Details |
|---|---|---|---|
| DAC triggers and DMA (`dac_trigger`, `dac_start_dma`, `timer_trigger_start`) | L552, G564, G071 | a scope on PA4 | [tests/to-test/dac-rtc.md](tests/to-test/dac-rtc.md) |
| RTC date alarm (`rtc_alarm_at`) | F030R8 and L552 first, then G564, F401 | nothing; mind the L552 backup-domain trap | same file |
| I2C background transfers, DMA, target mode | F030R8, L552 (TZEN=1), G564; F401 last | I2C1 wired to I2C2 on one board, 4.7 kOhm pull-ups; a real device for NACK | [tests/to-test/i2c.md](tests/to-test/i2c.md) |
| SPI interrupt transfers | F030R8, L552, G564 | MOSI to MISO loopback, an analyser for CS timing | [tests/to-test/spi-i2s.md](tests/to-test/spi-i2s.md) |
| SPI target mode | two boards (F030R8 as controller) | SCK, MISO, MOSI, NSS, ground | same file |
| I2S | F401 (SPI2), G071 (SPI1), G564 | analyser with I2S decoder, or a PCM5102-style DAC | same file |

Check first, because they decide whether more is wrong:

1. **I2C DMA above 255 bytes**: one DMA transfer spans the `RELOAD` chunks, where
   ST's HAL re-arms per chunk. **F030 reads above 255 bytes** use the HAL's
   1-byte-reload workaround.
2. **I2C target NACK bit**: written from memory of the manual.
3. **G5 SPI target mode with `TSIZE = 0`**, and the **G5 I2S stop sequence**
   (`CSUSP` / `SUSP`).
4. **F4/G0 I2S 24 and 32-bit samples**: the half-word order (`I2S_WORD`) and where
   the 24 bits sit; the I2S pin and AF numbers are in no `BOARD_PINS` yet.
5. **DAC**: whether the output glitches when `dac_trigger` switches the channel
   off, and the G5 DAC request 2 on GPDMA2 channel 4.
6. **RTC alarm**: the F4 alarm vector and EXTI line 17 (from memory), G5
   `RTC_SECCFGR.ALRASEC`, and the F030's shared alarm A (`rtc_wake_after` and
   `rtc_alarm_at` replace each other there).
7. **Default DMA channels** for the new routes are not from ST sources. On G0 and
   L5 the DAC and I2C1 defaults share channels, so name them in `CFG_DMA_USES`.
8. **Not compared with the reference manuals or errata** (only with ST's HAL/LL):
   all of the above. Errata for the F4 I2S slave, F0 SPI slave TXE, and the
   per-chip I2C and SPI sheets are open.
9. The clang and clangd parts of `tools/selfcheck.sh` were not run on this
   code; run the full script on a machine that has them.

When a test passes, move it to "Verification status" and delete it from its file.

## Verification status

What has been checked, so you know what to trust:

- `tools/selfcheck.sh`, with GCC 13 and clang/lld/clangd 18: every board and
  TrustZone variant builds without warnings, vector tables and TrustZone
  instructions are right, the host driver tests pass, impossible settings are
  refused, and `clangd --check` reports nothing on any `.c`/`.h` file.
- **Run on hardware** (GCC and clang): the F030R8 and the L552 with TrustZone
  (80 and 110 MHz): clocks, UART (polled, interrupt, DMA), SPI and ADC with DMA,
  timers, PWM, EXTI, flash storage, CRC, RNG, DAC, SHA-256 and HMAC (L552), RTC with timed wake-up, watchdog, Standby, F030 Stop, `fw flash` and
  `fw debug` (F030). Low-power modes count only with the debugger's keep-clocks
  bits cleared: checked that way are F030 Stop and Standby, and L552 Standby.
  Stop on the L552 (secure image only) has not been checked that way.
- **Not run on hardware:** the G564RE, G071RB and F401RE; the L552 without
  TrustZone; SPI and I2C against a real device; USB on the G564 and F401. Board pin data comes from ST
  user manuals and, for G5, from Zephyr's board port and ST's DFP descriptors.
- **G5 TrustZone** builds and links, but never ran. `fw provision-tz` for G5
  writes the flash registers directly (keys from ST's LL header): TZEN first,
  then the secure watermarks through the secure register alias. Unverified:
  that OpenOCD's accesses there are secure, so read the printed values.
