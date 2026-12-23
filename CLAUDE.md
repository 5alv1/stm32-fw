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
./fw vendor [--all]            # fetch CMSIS headers for the current board's family (--all: every family; selfcheck and CI need it)
./fw use <board> [--tz]        # select board; regenerates compile_commands.json + .vscode/launch.json
./fw build [-t clang]          # build (gcc default, clang + lld also supported)
tools/selfcheck.sh             # ALL verification that does not need hardware; run after every change
tools/selfcheck.sh --quick     # edit loop: build + host test + vectors, first toolchain; --board <b> limits it; never a substitute for the full run
make BOARD=<b> TZ=1 V=1        # raw build with full command lines
```

`tools/selfcheck.sh` must end with `ALL CHECKS PASSED` before you call work done.
It builds every board and TZ variant (warnings count as failures), checks every
vector table, checks the TrustZone instructions and veneers, and runs
`clangd --check` on every `.c`/`.h` file (no errors allowed; `--check` does not
print warning-level diagnostics, so those are caught only by the builds).

Hardware commands (`flash`, `debug`, `monitor`, `provision-tz`) need a
connected board. Never run `./fw provision-tz --yes` or `./fw erase` unless the
user explicitly asks: provisioning changes option bytes, and undoing it erases
the chip.

## Architecture: where things go

| Layer | Path | Holds | Rule |
|---|---|---|---|
| app | `app/nonsecure/` (also the single image), `app/secure/` | application, `app/config.h` (`CFG_*`) | no register access |
| board | `boards/<b>/` | `board.mk` (chip, memory, debug target), `board.h` (crystal, `BOARD_CONSOLE`, `BOARD_PINS`), optional `board.c` | facts about the PCB only |
| chip | `chip/<family>/` | `chip.h` (clock math + limits + `UART_<INST>_*` + `GPIO_CLK_ENABLE`), `rcc.c`, `tz.c` | facts about the silicon family |
| drivers | `drivers/` | peripheral drivers **by IP version** (`gpio_v2`, `usart_v1/v2`, `spi_v1/v2/v3`, `i2c_v1/v2`, `adc_v1/v2/v3`, `exti_v1/v2`, `tim`, `iwdg`); `usb_core` (the device API, `include/usb.h`) has no registers and sits on `include/usb_dcd.h`, `usb_serial` is written on `usb.h` alone. The controller interface is what `usb_fs` (L5, G5) and `usb_otg` (F4) implement | no family `#ifdef`s; family differences go through chip.h macros |
| core | `core/`, `include/` | startup, linker template, SysTick, runtime helpers, public headers | generic Cortex-M only |
| libraries | `fw.libs`, `libs/` (fetched), `tools/libs.py` | reusable code from git remotes: `include/<name>.h` (all exposed functions), `src/`, `example/`, `docs/`, `fw.libs`, `fw.boards` (boards it is limited to), `fw.worlds` (TrustZone worlds it supports; the project's `world=` in `fw.libs` picks) | like app: driver APIs, no registers; `fw lib new` writes the skeleton |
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
- VS Code: `fw compdb` covers the current board only: its selected flags
  first, then its TZ variant and test programs. Other boards' and families'
  files are deliberately left out (the owner wants IntelliSense for the board
  fixed for the project); `fw compdb --all` keeps the all-boards database that
  `tools/selfcheck.sh` needs for `clangd --check`. A new generated or optional
  source must appear in some build of the current board, or clangd will guess
  its flags.

## Facts learned the hard way (keep these true)

- L5 voltage range 2 (up to 26 MHz) needs more flash wait states than ranges 0
  and 1: one per 8/16/26 MHz, not per 20.
- `millis()` stands still while interrupts are masked and in a handler above
  SysTick's priority: `flash_ll_wait` also counts SysTick's wrap flag.
- Clock limits are from ST's HAL/LL (`stm32g5xx_hal_rcc.h` wait-state table,
  `stm32g5xx_ll_flash.h` WRHIGHFREQ ranges, the CubeG5 G564RE examples at
  280 MHz). G5: APB <= 140 MHz, ADC kernel <= 80 MHz (`RCC_CCIPR5.ADCDIV`).
  L5 has no boost bit: above 80 MHz is voltage range 0 plus a temporary AHB /2
  while switching. `tests/host/test_clock.c` runs `clock_init()` natively.
- `CFG_DMA_USES` (include/dma.h) assigns or checks channels at build time. A new
  route in chip.h is wrapped in `FW_DMA_PICK(name, ...)` and added to
  `CHIP_DMA_NAMES`; `tests/dma_uses.c` holds the cases selfcheck builds.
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
  (`BOARD_TZ_NS_IRQS` and `CFG_TZ_NS_IRQS` route them; `include/tz_irq.h` makes an unlisted one a build error, so a new call that enables an interrupt needs `FW_CHECK_NS_IRQ` and a case in `tests/tz_irq.c`). G5 is the same, with MPCBB `SECCFGR[]` (set bit = secure) instead of `VCTR[]`, 8 KB flash pages, and three SRAMs with one MPCBB each. RCC/PWR `SECCFGR` reset to 0 (non-secure) on both. The non-secure FPU needs `SCB->NSACR`
  CP10/CP11.
- TrustZone peripherals: `BOARD_TZ_S_PERIPHS`/`CFG_TZ_S_PERIPHS` (include/tz_periph.h)
  list driver stems. A new peripheral instance in a TZ family's chip.h also gets
  `<stem>_TZSEC(op) = op(<SECCFGR register>, <NAME>)` (GTZC_CFGRn_<NAME>_Msk, from
  the device header), and `_REG` for the build check; the name must reach
  `CHIP_TZSC_SECURE` only through `##`, since the header defines USART1 and the
  like as macros. A new `*_init` macro takes `FW_CHECK_NS_PERIPH(inst)` and a case
  in `tests/tz_periph.c`. Not run on hardware.
- L5 Nucleo console = LPUART1 on PG7/PG8, AF8. Port G needs `PWR_CR2_IOSV`
  (`boards/nucleo_l552ze_q/board.c`).
- G5 console = LPUART1 on PA2/PA3, **AF3** (from ST's DFP pin descriptor), on
  APB3. GPIO enables start at `RCC_AHB4ENR` bit 9. HSI is 64 MHz, and the
  reset value of `RCC_CR` (0x23) means HSIDIV=/1.
- USB packet memory takes 16-bit accesses on the L5 (`usb_fs_v1.h`) and 32-bit
  ones on the G5 (`usb_fs_v2.h`); a byte or a wider access is not the same thing.
- L5 `RTC_SMCR` and `TAMP_SMCR` keep their protection across resets (ST
  documents non-secure after a backup domain reset), and either one securing
  something hides the RTC's RCC bits from non-secure code; the secure image
  releases both. A debugger cannot halt a chip in Standby: connect
  under reset.
- The L5 hash unit never finishes an HMAC with an empty key: `hash.c` sends one
  zero byte instead (the same key to HMAC).
- A PLL in use cannot be switched off, and `pwr_stop`'s WFI returns without
  stopping if an interrupt is pending: `clock_init` leaves the PLL first.
  `pwr_standby` must leave nothing pending. The G5 wakes from Stop on 64 MHz
  HSI, so flash wait states are raised before WFI.
- L5 voltage range 2 (up to 26 MHz, and the reset range) has no USB and no RNG
  (datasheet DS12737).
- `USART_BRR` is 16 bits; only an LPUART's is 20, with a minimum of 0x300.
- On `usart_v1`, DMA never clears TC. The G5's SPI needs `AFCNTR`, or its pins
  float whenever SPE is off. A masked EXTI line can still be pending on a shared
  vector.
- The RTC's wake-up counter is 16 bits (WUCKSEL 6 adds 65536).
- L5 with TZEN=1: in the boot where the RTC is released or the backup domain
  reset, the non-secure world can neither see nor change the RTC bits of
  `RCC_BDCR` (seen on the L552), so `tz_init` selects and enables the clock.
- The G5 USB peripheral raises VTRX before the packet and its count are written:
  wait before reading either.
- The DAC's high-frequency mode is in `CR` on the L5 and `MCR` on the G5.
- L5 SRAM2 is erased by a backup domain reset, so the board's RAM is SRAM1 only.
- F030: instructions fetched from flash right after a Stop wake-up can be
  corrupted (HardFault, depending on code placement), so `pwr_stop` waits in RAM.
- OpenOCD's `stm32f0x.cfg` (and `stm32l5x.cfg`: `DBGMCU_CR` read back 6) sets `DBG_STOP`/`DBG_STANDBY` in `examine-end`, which
  keeps clocks on: for low-power tests override the hook
  (`stm32f0x.cpu configure -event examine-end {}`) and clear `DBGMCU_CR`.
- L5 flash erase/program only works in voltage range 0 or 1 (RM0438 6.3.5), but
  reset is range 2 and `clock_init` stays there up to 26 MHz: `CHIP_FLASH_PREPARE()`
  (chip.h, run by `flash_ll_unlock`) moves to range 1 and leaves it. VOS is
  writable from the non-secure side unless RCC `CKSYSSEC` is set.
- The owner's L552 is revision Z (REV_ID 0x2001): ES0448 2.2.2 (Stop 2 PA15
  pull-up, `UCPD_DBDIS`) and 2.18.4 (USB in range 1) are revision A only.
- `pwr_stop` clears CSBF too, so `pwr_woke_from_standby()` is only valid before it.
- HSE start-up (`HSERDY`) is an unbounded wait on purpose: no safe fallback.
- F4 flash write read-back is safe: a write updates a cached line (RM0368
  3.5.4) and the erase flushes both caches at lock.
- `tests/hash_kat.c` covers SHA-256 padding boundaries (55..128 bytes) and HMAC
  keys/messages of 63, 64, 65 bytes; answers from Python hashlib/hmac.
- Every peripheral clock enable reads its RCC register back (`CHIP_RCC_ENABLE`
  in chip.h: an expression, since `adc_init` uses it in a comma expression).
- `HSEBYP` can only be written while HSE is off: its own write before `HSEON`.
- G0's instruction cache is flushed with ICEN=0 (RM0444 3.3.8) after a flash
  erase or program (`CHIP_FLASH_CACHE_FLUSH`); L5 has no such bits.
- `delay_ms(n)` waits n plus one tick: the start falls in the middle of a tick.
- G5 `DAC_MCR.HFSEL`: 000 below 80 MHz, 001 from 80, 010 from 160 (RM0514).
- ADC: ADEN written within 4 ADC clocks after ADCAL is silently dropped, so set
  it again (only while it reads 0) until ADRDY. G0: write `CHSELR` only when the
  selection changes, then wait for CCRDY.
- A GPDMA channel's RESET works only from a steady state (suspended, or
  disabled): `dma_ll_stop` returns a timeout instead of resetting blindly. A DMA
  restart clears the hardware flags first and then `seen[]`.
- A timer compare value of ARR+1 does not fit 16 bits at ARR = 0xFFFF: 100 % is
  then OCxM forced active (0b101).
- Closing an armed F4 OTG OUT endpoint needs SGONAK, BOUTNAKEFF, EPDIS, EPDISD,
  CGONAK (ST's `USB_EPStopXfer`).
- A UART interrupt already pending in the NVIC survives masking RXNEIE: the
  dispatcher returns when RX is not armed, instead of `Default_Handler`.
- The host simulation (plain memory) cannot show the order of register writes:
  tests that need it compile the driver a second time with wrapped macros.
- G5 AES (from ST's U5 HAL, same registers): `DATATYPE` swaps data only; key and
  IV registers take the number most significant byte first (`KEYR7`/`KEYR3` hold
  the first four key bytes). GCM's IV block is the 96-bit IV and the counter 2.
  `NPBLB` is set for a partial last block in GCM *encryption* only.
- G5 headers aren't in a `cmsis-device-g5` repo: ST ships C5/G5/H7P only in
  `STMicroelectronics/stm32g5xx-dfp` (same `Include/` layout, plus `SVD/`,
  `Descriptors/pinout`, `Descriptors/clock` JSON with clock-mux defaults).
- GNU ld needs `--section-start=.gnu.sgstubs=...` as well (Makefile, secure
  link): the script's address alone gives "no address assigned to the veneers".
- F0's I2C1 kernel clock is HSI (8 MHz) after reset, not PCLK. G5's SPI1/2,
  I2C1 and ADC kernel clocks default to bus clocks (DFP `Descriptors/clock`).
- Ubuntu's plain `gdb` is x86-only (`set architecture arm` fails); `fw doctor`
  detects this.
- A TIM's `EGR=UG` sets UIF a moment later than the next register write, so
  clearing SR afterwards leaves an interrupt pending (first tick at 0 ms on F030
  and L552). `timer_setup` sets `CR1.URS`.
- The non-secure SAU flash region must run to the end of flash: `NS_FLASH_LEN`
  stops short of `FLASH_STORAGE`, and `flash.h` then SecureFaults.
- L5 TZEN=1: after a reset the SAU is off and the debugger reads non-secure flash
  as zeros, so `program ... verify` of the NS image always fails. `fw flash`
  verifies it with `SAU_CTRL.ALLNS` set and `flash verify_bank`.
- G5 MPCBB blocks are 512 bytes, not the L5's 256 (RM0514 5.4.4): 32 blocks
  (16 KB) per `SECCFGR`, so SRAM1/2/3 have 2/4/1 registers, and `TZ_S_RAM` is a
  multiple of 512. `include/tz_sram.h` is tested by `tests/host/test_tz_sram.c`.
- L5 flash watermarks (`FLASH_SECWMxR`) count 2 KB pages with DBANK=1 and 4 KB
  with DBANK=0 (RM0438): `fw provision-tz` reads `FLASH_OPTR` on the chip first.
- L5 USB errata (ES0448): 2.18.3 needs an 800 ns wait after CTR before reading
  packet memory; 2.18.4 USB in voltage range 1 on revision A.
- Standby wake-up flags: F0/F4 clear CWUF with the wake-up sources disabled and
  then enable them (ES0219 2.1.1); L5/G0 enable the pin first, then clear.
- F0 `OSPEEDR` high speed is 11 (10 is not "high"); `CHIP_GPIO_SPEED` maps it.
- L5 SRAM needs a dummy read after reset before its first use (ES0448 2.2.19).
- `rtc_wake_after(N)` is N-1..N+1 s with a wake-up timer, up to 1 s early on the
  F030's alarm; an `OUT` pin is low from its `gpio_config` until written (ODR resets to 0).

## Verification status

Verified on the owner's machine (2026-12-13): all of `selfcheck.sh` with GCC 13.2
and clang/lld/clangd 18, including the driver smoke test, the host driver tests
and the alternative clock configurations. The clang tools were unpacked into a
temporary directory, so they are not installed there.

**Run on hardware** (2026-12-13; gcc and clang): the F030R8 and the L552 with
TrustZone (80 and 110 MHz): clocks (also F030 HSE bypass), UART polled /
interrupt / DMA on every wired port, `CFG_DMA_USES`, SPI and ADC with DMA,
timers, PWM, EXTI, flash storage, IWDG, CRC, RNG and DAC (2026-12-14; the
last two on the L552 only), SHA-256 and HMAC (L552), RTC with wake-up from Stop
and Standby, Standby, F030 Stop, `fw flash`,
`fw debug` (F030). The low-power runs of that date had OpenOCD's keep-clocks
bits set, so only the list below counts for them.

**After the HAL review fixes** (2026-12-15, debug bits cleared): the F030 ran
Stop (entered, and refused by a pending interrupt), 20 Stop cycles in a row and
Standby wake-ups with GCC and clang; the L552 ran the RTC clock selection over
two boots, a 70000 s wake-up setting, ADC overrun recovery, DAC at 110 MHz, RNG
and Standby. Not run: a real Stop on the L552 (only the secure image can), the
new I2C data hold against a device, and `RNG_HTCR` reads back 0 on the L552.

**After HAL review rounds 2-5** (2026-12-16; independent comparisons with ST's
HAL/LL, manuals and errata): the same F030 and L552 runs pass with GCC and clang,
plus SHA-256 block boundaries, flash writes at 16 MHz on the L552, UART DMA
followed by SPI DMA on the F030, `rtc_set` with a wake-up armed on the F030, and
`rng_read` after a real Stop 2 on the L552 (entered by the test itself:
`pwr_stop` is not in the non-secure image).

**USB on hardware** (2026-12-17): `tests/usb_echo.c` on the L552 with TrustZone,
gcc and clang, against a Linux host: enumeration, echo from 1 to 1000 bytes and
of 1 MiB, 30 port reopens, 10 re-enumerations after a reset.

The same day `tests/usb_composite.c` on the L552: HID and UAC1 in one device
against usbhid and snd-usb-audio (interrupt and isochronous IN, alternate
settings, class requests with data).

**Not verified:** isochronous OUT and remote wake-up anywhere; USB on the G5 and F4, and on the L552 a physical unplug,
suspend/resume and a host halting an endpoint; the G5, G0 and F4; the L552 with TZEN=0; SPI and I2C against a
real device (only NACK and MISO levels were seen). Check first on the G5:
`adc_v3` calibration sequence and `spi_v3`, both written from headers only, and
that non-secure code can read the factory data (`CHIP_TZ_NS_FACTORY_BASE`).

**Open questions that need hardware**, from the reviews:
- G5 AES (`drivers/aes.c`, unrun): ST has no G5 HAL, so the sequence is the U5's
  (`stm32u5xx_hal_cryp.c`). Check `IPRST` clears the key and IV registers, that
  `CCF` and the final phase behave with `MODE` left as set for decryption, and
  that the unit is happy with a header phase entered and left with no header.
- G5: whether `RCC_RTCCR.RTCDRST` erases SRAM1/2 (RM0514 Table 35 reads that
  way). Test before `rtc_init` ever changes the RTC clock source on a G564.
- G5: whether `RNG_SR.SECS` reads 1 during the start-up tests (`rng_read` would
  then fail), and seed-error recovery without ST's oscillator masking (ES0656 2.9.1).
- G5: a previously secured RTC stays secure across resets; `tz.c` does not release it.
- G5: whether `spi_transfer` can return before the last trailing SCK edge (it
  waits for RXP, not TXC): look at CS and SCK with an analyser.
- L5, G5: whether Standby is entered and left again when an RTC wake-up flag is
  already set at the call (F0/F4 reset instead).
- G0, L5, G5: `rtc_get` / `rtc_is_set` before `rtc_init` after a reset read the
  RTC with its APB clock off.
- USB: clear-halt arriving together with a finished bulk packet (a packet can be
  duplicated or lost in that window). After Stop, USB needs `chip_usb_enable()`.

**Known limits, not fixed:** 400 kHz I2C with a kernel clock under 10 MHz (ES0219
2.8.5: always on the F030's I2C1); LPUART at a non-integer clock/baud ratio
between 3 and 4 (ES0448 2.15.1); `CFG_TICK_HZ` of 10 or less shortens the I/O
timeouts to one tick; a custom L5 board with an HSE above 26 MHz is accepted in
voltage range 2; `EXTI` mask and `USART_CR3` updates are read-modify-writes
without masking, so a handler changing the same register in that window loses
its change; `uart_rx_start` does not end a running DMA reception (call
`uart_stop_dma` first).

The HAL review loop ended on 2026-12-17: for every area, the last independent
comparison with ST's sources, manuals and errata found no bug.

Hardware bring-up of a board that has not run yet (G564RE first): check
OpenOCD/probe-rs support, flash, expect the banner on `./fw monitor` at 115200,
and only then try its maximum clock. TrustZone provisioning only after the user
agrees: `./fw provision-tz` (dry run), show the user, then `--yes`. If the UART
prints garbage: check `CFG_SYSCLK_HZ` was reached, the AF number, and the
LPUART `BRR_MUL`.

## Next steps (backlog, roughly by value)

1. **Clocks on hardware**: PLL1 on G5 is written from ST's drivers and tested
   only against simulated registers, so the board default stays at HSI 64 MHz.
   Try `CFG_CLK_SRC=CLK_SRC_HSE CFG_SYSCLK_HZ=160000000u` on the G564RE.
2. **G5 TrustZone, verify**: `chip/stm32g5/tz.c`, `core/tz_m33.c` and `fw provision-tz` (G5 branch) are written and link, but never ran. `G5_OPT_KEYS` matches ST's LL header, and ST also uses start > end for "no secure page". It sets TZEN, then the watermarks through the secure register alias (RM0514: they are secure). Unverified: that OpenOCD's accesses through it are secure; read the printed values after the first `--yes`.
3. **SVD files** for Cortex-Debug's peripheral view: G5's ship in the DFP and
   `fw vscode` picks them up automatically. For F0/L5, find a source (ST
   website, cmsis-svd project) and set `FW_SVD`.
4. **Hardware test of the new drivers**: I2C interrupt/DMA/target, SPI interrupt/target,
   I2S, DAC triggers/DMA, RTC date alarms are written but never ran: see README
   "To test on hardware" and `tests/to-test/`.
5. **Pin validation**: a tool that checks `BOARD_PINS` AF numbers against ST's
   pin data (`STM32_open_pin_data` XML, or DFP `Descriptors/pinout/*.json`).
- **TODO, needs a second device or wiring**: CAN/FDCAN (its internal loopback
  would allow a first test without a transceiver), (target mode and I2S are written,
  untested, see item 4).
- **Crypto** (G564 only): `aes.h` (GCM, CTR) is written from ST's U5 HAL and
  checked in the host test, but **never ran**: run `tests/aes_kat.c` on the
  G564RE first (see its open questions below). Then PKA signature verification;
  SAES, CCB and OTFDEC only with a concrete use.
6. **USB on hardware**: runs on the L552 (`tests/usb_echo.c`, a cable from CN1
   to the host); unplug and replug are still to try. Then the G564RE; the F401RE needs
   a connector wired to PA11/PA12.
7. **F1 support**: `gpio_v1.c` (CRL/CRH), F1 RCC.
8. Confirm the `probe-rs download` flags against the installed version, and
   check OpenOCD's `stm32l4x trustzone` / `option_write` offsets on real L5
   silicon.
