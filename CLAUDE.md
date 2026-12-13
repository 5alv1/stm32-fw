# CLAUDE.md

Guidance for Claude Code working in this repository. README.md is the user
documentation; this file covers how the code is meant to evolve and how to check
changes.

## What this is

A vendor-neutral STM32 firmware template and build system. Uses CMSIS headers
only: no HAL, no CubeMX, no ST tools. Linux-first and usable over SSH.
Configuration is C macros resolved at compile time, and an impossible
configuration must fail the build with a readable `_Static_assert` / `#error`
message.

The owner's boards: **NUCLEO-F030R8**, **NUCLEO-L552ZE-Q** (TrustZone) and
**NUCLEO-G564RE**. `nucleo_f401re` and `nucleo_g071rb` are example ports that
prove the layering. Keep them building, but the owner's boards come first.

## Commands

```sh
./fw vendor                    # fetch CMSIS headers for ALL families into vendor/ (IntelliSense needs all)
./fw use <board> [--tz]        # select board; regenerates compile_commands.json + .vscode/launch.json
./fw build [-t clang]          # build (gcc default, clang + lld also supported)
tools/selfcheck.sh             # ALL verification that does not need hardware; run after every change
make BOARD=<b> TZ=1 V=1        # raw build with full command lines
```

`tools/selfcheck.sh` must end with `ALL CHECKS PASSED` before you call work done.
It builds every board and TZ variant (warnings count as failures), checks every
vector table, checks the TrustZone instructions and veneers, and runs
`clangd --check` on every `.c`/`.h` file (zero diagnostics allowed).

Hardware commands (`flash`, `debug`, `monitor`, `provision-tz`) need a
connected board. Never run `./fw provision-tz --yes` or `./fw erase` unless the
user explicitly asks: provisioning changes option bytes, and undoing it erases
the chip.

## Architecture: where things go

| Layer | Path | Holds | Rule |
|---|---|---|---|
| app | `app/`, `secure/` | application, `config.h` (`CFG_*`) | no register access |
| board | `boards/<b>/` | `board.mk` (chip, memory, debug target), `board.h` (crystal, `BOARD_CONSOLE`, `BOARD_PINS`), optional `board.c` | facts about the PCB only |
| chip | `chip/<family>/` | `chip.h` (clock math + limits + `UART_<INST>_*` + `GPIO_CLK_ENABLE`), `rcc.c`, `tz.c` | facts about the silicon family |
| drivers | `drivers/` | peripheral drivers **by IP version** (`gpio_v2`, `usart_v1/v2`, `spi_v1/v2/v3`, `i2c_v1/v2`, `adc_v1/v2/v3`, `exti_v1/v2`, `tim`, `iwdg`) | no family `#ifdef`s; family differences go through chip.h macros |
| core | `core/`, `include/` | startup, linker template, SysTick, runtime helpers, public headers | generic Cortex-M only |
| libraries | `fw.libs`, `libs/` (fetched), `tools/libs.py` | reusable code from git remotes: `include/<name>.h` (all exposed functions), `src/`, `example/`, `docs/`, `fw.libs` | like app: driver APIs, no registers; `fw lib new` writes the skeleton |
| tools | `tools/`, `fw` | generators, fetch, checks, CLI | Python (external packages only from `.venv`), POSIX sh |

Include model: `fw.h` = `fw_base.h` (device header + `config.h` + `board.h`)
+ `chip.h`. `chip.h` includes `fw_base.h`, never `fw.h`. A cycle breaks clangd
(`pp_including_mainfile_in_preamble`). Every header must open cleanly on its
own in an editor.

Per-instance peripheral data uses token pasting: `BOARD_CONSOLE` is a stem like
`UART_LPUART1`, and `chip.h` defines `UART_LPUART1_REG`, `_CLK_ENABLE()`,
`_CLK_HZ`, `_IRQN`, `_ISR`, `_BRR_MUL`. Don't use the CMSIS instance macro
(`USART2`) as the stem: it expands to a pointer cast before pasting.

Frequencies (`SYSCLK_HZ`, `APB1_HZ`, ...) are compile-time constants. Keep it
that way: on Cortex-M0 there's no hardware divide, and constant BRR values
avoid pulling in division helpers.

Driver API (README "Drivers"): the register pointer is the handle; `*_init` is a
macro taking a `<PERIPH>_<INSTANCE>` stem so dividers are computed and asserted
at compile time; blocking calls return `enum fw_status` (`include/status.h`).
Each chip picks its IP versions in `chip.mk` (`DRIVER_SRCS`) and `FW_*_VERSION`
in `chip.h`. Calls that enable an interrupt take an optional handler
argument, and the handler the user defines by name keeps working. A new timer
goes into `TIM_VECTORS` (a new UART into `UART_VECTORS`) in `chip.h`. A new API also goes into `tests/hal_smoke.c`, or its macros are
never compiled. Driver logic is tested in `tests/host/` (`make BOARD=x
host-test`): extend it with every driver change.

## Conventions

- C11, freestanding, `-nostdlib`. `core/support.c` provides `mem*`, the
  `__aeabi_mem*` names clang emits, and (clang + ARMv6-M only) integer
  division. Don't add libc calls.
- Register field values come from header `_Pos`/`_Msk` macros. Raw encodings
  (e.g. `SW_PLL 3u`) get a named local `#define` and a comment naming the
  register.
- Generated files live in `build/`, never in the source tree. The vector table
  comes from the device header's `IRQn_Type` (`tools/gen_vectors.py`), and the
  linker script is `core/link.ld.in` run through the preprocessor with sizes
  from `board.mk`.
- Code style: `.clang-format` is a starting point the owner may change. Don't
  reformat files you aren't otherwise touching. `vendor/` is never edited.
- The build never touches the network; only `fw lib add/sync/check` and
  `fw vendor` do. `lib sync` never discards work in `libs/`.
- Python: external packages are allowed, installed in `.venv` from
  `requirements.txt` (never committed). The firmware build stays stdlib only,
  and `fw` runs without the venv; code needing a package runs under
  `venv_python()`.
- The HAL reference is `docs/hal/`: update it when a driver API changes. Each page
  ends with a "Useful macros" section.
  `docs/index.md` and other top-level pages belong to the project.
- Docs: Markdown in `docs/`, exported by `tools/docs.py`. A library's
  `docs/API.md` is generated from its public header. Never write into
  `libs/<name>/` while exporting, and escape all HTML in library content.
- Fuzzing: harnesses are `fuzz/*.c` (`LLVMFuzzerTestOneInput`), fuzzer
  agnostic. A new or changed driver API also needs its model in
  `core/fuzz/host/fw_host.c` (and registers/stems in the host
  `fw_host_device.h` / `chip.h`), or rehosted harnesses stop linking. Keep the
  in-place protocol (`core/fuzz/target_runner.c`, `tools/fuzz.py`) in step.
- `fw` settings: flag > env `FW_*` > `fw.env` > default. New settings go in
  `DEFAULTS` with a comment, the README table, and `fw doctor` if they can be
  checked.
- Debugger: anything GDB-compatible, `FW_GDB` + `FW_GDB_FLAGS`. Session
  commands go in the generated `build/<b>/fw-debug.gdb` and must stay plain
  GDB (works with gdb-multiarch, pwndbg, gef).
- VS Code: `fw compdb` puts the current board's flags first, then adds every
  other board's and TZ variant's unique files, so no file is ever red. A new
  generated or optional source must appear in some build, or clangd will
  guess its flags.

## Facts learned the hard way (keep these true)

- DMA routes (`*_DMA` in chip.h): G0/L5/G5 request numbers are from ST's LL
  headers; F0 channels and F4 stream/channel pairs are from ST's Cube example
  projects. Don't add one without such a source. `drivers/dma_v1.c` = F0/G0/L5,
  `v2` = F4 streams, `v3` = G5 GPDMA.

- `flash.c` must never erase the program: the check is against `_image_end`
  from the linker script, on the start of the erase unit, not on `addr`.
  Keep `FLASH_STORAGE` (board.mk) out of the linker's FLASH region.

- lld needs the veneer section at an explicit address:
  `.gnu.sgstubs NSC_ORG : { ... } > NSC`. A region alone fails with "no
  address assigned to the veneers output section".
- llvm-objcopy 18 has no `--change-addresses` / `--change-section-lma`, so
  `tools/hex_rebase.py` shifts the secure hex from 0x0C… to 0x08… for
  programmers.
- `alias("Default_Handler")` must point to a function in the same translation
  unit, so `Default_Handler` lives in the generated `vectors.c`.
- L5 TrustZone: GPIO `SECCFGR` and SRAM MPCBB `VCTR` reset to all-secure once
  TZEN=1; TZSC peripherals reset to non-secure; NVIC lines reset to secure
  (`BOARD_TZ_NS_IRQS` routes them). G5 is the same, with MPCBB `SECCFGR[]` (set bit = secure) instead of `VCTR[]`, 8 KB flash pages, and three SRAMs with one MPCBB each. RCC/PWR `SECCFGR` reset to 0 (non-secure) on both. The non-secure FPU needs `SCB->NSACR`
  CP10/CP11.
- L5 Nucleo console = LPUART1 on PG7/PG8, AF8. Port G needs `PWR_CR2_IOSV`
  (`boards/nucleo_l552ze_q/board.c`).
- G5 console = LPUART1 on PA2/PA3, **AF3** (from ST's DFP pin descriptor), on
  APB3. GPIO enables start at `RCC_AHB4ENR` bit 9. HSI is 64 MHz, and the
  reset value of `RCC_CR` (0x23) means HSIDIV=/1.
- G5 headers aren't in a `cmsis-device-g5` repo: ST ships C5/G5/H7P only in
  `STMicroelectronics/stm32g5xx-dfp` (same `Include/` layout, plus `SVD/`,
  `Descriptors/pinout`, `Descriptors/clock` JSON with clock-mux defaults).
- GNU ld needs `--section-start=.gnu.sgstubs=...` as well (Makefile, secure
  link): the script's address alone gives "no address assigned to the veneers".
- F0's I2C1 kernel clock is HSI (8 MHz) after reset, not PCLK. G5's SPI1/2,
  I2C1 and ADC kernel clocks default to bus clocks (DFP `Descriptors/clock`).
- Ubuntu's plain `gdb` is x86-only (`set architecture arm` fails); `fw doctor`
  detects this.

## Verification status

Verified with clang 18 / lld 18 and clangd 18 (before the drivers were added):
builds, vector tables, TrustZone binaries, zero clangd diagnostics. Verified on
the owner's machine (2026-12-13) with GCC 13.2: all of `selfcheck.sh` including
the driver smoke test. That machine has no `ld.lld` or `clangd`, so the clang
link and clangd checks have not run on the drivers (clang-18 compiles them
without diagnostics).

**Not verified:** anything on real hardware. Check first on the G5: `adc_v3`
calibration sequence and `spi_v3`, both written from headers only. First tasks:

1. `./fw doctor`, then `TOOLCHAINS="gcc clang" tools/selfcheck.sh`. Fix
   anything GCC-specific: warnings flagged as failures, `-nostartfiles`,
   libgcc for M0 division.
2. Hardware bring-up, in this order. Expect the banner on `./fw monitor` at
   115200:
   - F030R8: `./fw use nucleo_f030r8 && ./fw flash && ./fw monitor` (48 MHz banner, LED PA5).
   - L552 without TZ (factory TZEN=0): `./fw use nucleo_l552ze_q && ./fw flash` (80 MHz, green LED).
   - G564RE: check OpenOCD/probe-rs support for G5 first (it is a Nov 2026 part). Then the TZ variant, same provisioning rules as L5 (it has one LED, so no secure-LED blink; expect "[secure calls: N]" only).
   - L552 with TZ: only after the user agrees to provisioning. Run
     `./fw provision-tz` (dry run), show the user, then `--yes` only if they
     approve. Expect the green LED from NS, the red LED toggled through the
     secure gateway, and "[secure calls: N]" lines.
3. If UART prints garbage: check `CFG_SYSCLK_HZ` actually reached (read
   `SystemCoreClock` / RCC registers in GDB), the AF number, and LPUART BRR_MUL.

## Next steps (backlog, roughly by value)

1. **G5 PLL1** (`chip/stm32g5/`): PLL1CFGR (SRC, RGE, VCOSEL, M, enables),
   PLL1DIVR (N, P, Q, R), PWR_VOSCR VOS, FLASH_ACR LATENCY + WRHIGHFREQ. The
   wait-state/VOS table must come from the G5 reference manual (or the DFP
   `Descriptors/clock` JSON if it has limits). Don't guess it. Target the
   Nucleo's 24 MHz HSE → 160 MHz (Zephyr uses M=3, N=40, P=2).
2. **G5 TrustZone, verify**: `chip/stm32g5/tz.c`, `core/tz_m33.c` and `fw provision-tz` (G5 branch) are written but only compiled, never linked or run. Run `tools/selfcheck.sh`, then check `G5_OPT_KEYS` in `fw` and the SECWM "no secure page" encoding (start 31 > end 0) against the G5 reference manual before `--yes`.
3. **L5 above 80 MHz**: voltage range 0 + EPOD boost, up to 110 MHz.
4. **SVD files** for Cortex-Debug's peripheral view: G5's ship in the DFP and
   `fw vscode` picks them up automatically. For F0/L5, find a source (ST
   website, cmsis-svd project) and set `FW_SVD`.
5. **DMA** (F4 streams, F0 fixed channels, G0/L5 DMAMUX, G5 GPDMA). Request
   numbers are not in the CMSIS headers: take them from the reference manuals.
   Then DMA/interrupt variants of the UART, SPI, I2C and ADC drivers.
6. **Pin validation**: a tool that checks `BOARD_PINS` AF numbers against ST's
   pin data (`STM32_open_pin_data` XML, or DFP `Descriptors/pinout/*.json`).
7. **F1 support**: `gpio_v1.c` (CRL/CRH), F1 RCC.
8. Confirm the `probe-rs download` flags against the installed version, and
   check OpenOCD's `stm32l4x trustzone` / `option_write` offsets on real L5
   silicon.
