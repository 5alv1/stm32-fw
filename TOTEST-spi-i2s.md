# To test on hardware: SPI interrupts, SPI target mode, I2S

Nothing below has run on a chip. Everything passed `tools/selfcheck.sh` (builds,
host simulation with plain memory, clangd, TrustZone interrupt checks), which
cannot show timing, flag behaviour or electrical behaviour. Wiring uses
jumper wires between two boards, or a board and a logic analyser / audio codec.

Sources compared (from ST's HAL/LL on disk, not from the manuals): `stm32f4xx`,
`stm32f0xx`, `stm32g0xx` `_hal_spi.c` / `_hal_i2s.c`, `stm32g5xx_hal_spi.c`,
`stm32g5xx_hal_i2s.c`, `stm32g5xx_ll_spi.h`, `stm32g5xx_ll_dma.h`,
`stm32g0xx_ll_dmamux.h`. No reference manual or errata sheet was available, so
every errata statement below is open (listed at the end).

## 1. SPI, interrupt-driven transfers (all boards)

Boards: NUCLEO-F030R8 (spi_v2), L552 (v2), G564 (v3), F401 (v1), G071 (v2).

Wiring: SPI1 loopback, MOSI to MISO (F030: PA7 to PA6, AF0; check `BOARD_PINS`),
no device. Chip select is a free pin on an analyser.

Test:
1. `spi_init(SPI_SPI1, 1000000u, 0); spi_irq_enable(SPI_SPI1, 2u);`
   `spi_transfer_irq(SPI1, tx, rx, 64, on_done)` with `tx` = 0..63. Expect:
   `on_done(FW_OK)` once, `rx == tx`, `spi_irq_status() == FW_OK`, 64 bytes on
   the analyser with no gap longer than one interrupt latency.
2. Same at 8 MHz (F030) and at the maximum the chip allows: look for `FW_ERR_BUS`
   (overrun) at high rates. The ISR latency limits the rate; the rate where it
   first fails belongs in `docs/hal/spi.md`.
3. Start a second transfer inside `on_done` (chaining): expect no lost byte.
4. Call `spi_transfer_irq` while one runs: `FW_ERR_BUSY`. `spi_irq_abort` mid
   transfer: status `FW_ERR_BUS`, then `spi_init` and a new transfer works.
5. Master mode fault: connect NSS (hardware NSS is off in master, `SSM|SSI`) low
   during a transfer on F4/F0 and check it does not hang. Expected: not an
   error in this driver (SSM=1), so there should be none; a hang means a bug.
6. CS timing: release CS in `on_done` and check on an analyser that the last SCK
   edge is before CS rises, in mode 0 and mode 3, at 100 kHz and 8 MHz. This is
   the 20000-iteration BSY spin in `spi_irq.c`; v3 has none (no BSY wait; it
   relies on RXP meaning the last clock is out: open question below).
7. TrustZone (L552, G564 with `./fw use <b> --tz`): add `X(SPI_SPI1_IRQN)` to
   `CFG_TZ_NS_IRQS`; without it the build must fail (selfcheck covers that) and
   with it the transfer must complete (the interrupt reaches the NS image).

Unverified assumptions:
- Two bytes ahead of the received ones is safe: F4 (1-byte data register), F0/G0/L5
  (4-byte FIFO, FRXTH=1) and G5 (FIFO depth per instance).
- TXE on v2 chips (F0, G0, L5) means "FIFO empty" and the ISR therefore runs once
  per byte; check the interrupt rate and whether `TXE` or `FTLVL` should be used.
- v3 `TXP` stays set while the FIFO has room; the driver masks `TXPIE` itself.
- `SPI_SR_OVR|MODF` clear sequences on v1/v2 follow the HAL macros; v3 uses
  `IFCR.OVRC|MODFC`.

## 2. SPI target (slave) mode

Needs two boards: F030R8 as controller (existing `spi_transfer`) and another as
target (L552, G564, F401, G071), SPI1 each. Wires: SCK, MISO, MOSI and NSS
(target NSS pin in `BOARD_PINS` as AF; controller drives CS from a GPIO), ground.
Pins: the SPI1 AF pins of each board (PA5/6/7, NSS PA4 on F0/F4/G0/L5; G5 per
its `board.h`).

Test:
1. Target: `spi_target_init(SPI_SPI1, 0, SPI_NSS_PIN); spi_transfer_irq(SPI1, reply, request, 4, on_done)`.
   Controller: CS low, `spi_transfer(SPI1, cmd, resp, 4)`, CS high. Expect target
   `request == cmd`, controller `resp == reply` shifted by what the preload
   allows. The first byte the controller reads is the target's first byte only if
   it was loaded before the first clock: record exactly what arrives (this
   decides the documentation of the first byte).
2. All four modes (CPOL/CPHA), at 100 kHz, 1 MHz and the fastest the controller
   can do. The target must sample correctly up to roughly pclk/8 on F0/F4, and the
   interrupt latency will limit the rate before that: measure.
3. `SPI_NSS_SOFT` with no NSS wire: continuous transfers, no chip select.
4. NSS handling: with `SPI_NSS_PIN`, raise NSS in the middle of a transfer and
   check how many bytes arrive and that the next transaction starts clean (the
   driver does not reset on NSS going high; a short transaction leaves
   `spi_transfer_irq` waiting: use `spi_irq_abort` then `spi_target_init`).
5. Blocking `spi_transfer` as target (with the controller idle): expect
   `FW_ERR_TIMEOUT` after `CFG_IO_TIMEOUT_MS`, and no BSY wait at the end.
6. DMA as target (`spi_transfer_dma` then `spi_dma_wait`): not covered by the
   host tests. On G5 `spi_dma_finish` skips the TXC wait for a target and `go()`
   skips CSTART (HAL: `LL_SPI_StartMasterTransfer` only `if mode == MASTER`).
7. Underrun: controller clocks more bytes than the target loaded. G5 should send
   `0xFF` (`UDRDR`); record what F0/F4/G0/L5 send.

Unverified assumptions:
- G5 target with `TSIZE = 0` (endless). ST's HAL writes TSIZE = count for both
  roles; if the target stops or misbehaves with 0, set TSIZE in `spi_transfer_dma`
  and `spi_transfer_irq`.
- G5 `UDRCFG` left at its reset value (constant pattern from `UDRDR`).
- F0/F4/G0 slave `FRXTH`/`DS` (v2) copied from the master setup.
- Stale bytes: the receive drain at the start of `spi_transfer_irq` is the same as
  for the blocking call; a target with NSS low can have received bytes already.

## 3. I2S (F401: SPI2, G071: SPI1, G564: SPI1 and SPI2)

Pins (check against ST's pin tables, not verified here, add to `BOARD_PINS`):
- F401 I2S2: WS PB12 (AF5), CK PB13 (AF5), SD PB15 (AF5), MCK PC6 (AF5). Receive
  from a codec on SD in PB15 or use PB14 for ext. Check DS9716 (F401) tables.
- G071 I2S1: WS PA4 / PB0 (AF0), CK PA5 / PB3 (AF0), SD PA7 / PB5 (AF0), MCK PA6 (AF0).
  The existing board's SPI pins are PA5/PA6/PA7 (SCK/MISO/MOSI): I2S1 on the same
  pins is CK PA5, SD PA7. Verify with the datasheet pin table.
- G564 I2S1/I2S2: ask `Descriptors/pinout/*.json` in the DFP; AF numbers not checked.

Test setup A (no codec): a logic analyser with I2S decoder on WS, CK, SD, and for
an audio test a PCM5102A-style DAC (3.3 V, SCK tied low so it makes its own
clock, 16-bit Philips).
1. Master TX, `I2S_PHILIPS`, `I2S_16`, 48 kHz, circular 512-sample sine buffer,
   no MCK. Analyser: WS = 48 kHz (within 1 %, the compile-time figure
   `I2S_RATE()`), CK = 32 x WS, data MSB one clock after the WS edge, left in WS
   low. Listen/measure the sine.
2. Repeat for `I2S_MSB`, `I2S_LSB`, `I2S_16_EXT`, `I2S_24`, `I2S_32` (check the
   slot width and the sample alignment: 24-bit is right-aligned in the 32-bit
   word on F4/G0 with `CHLEN`; G5 uses `DATLEN_0` only).
3. `I2S_MCLK_OUT` at 48 kHz on the G071/G564 with a clock where `256 x 48000` divides
   (12.288 MHz multiples: set SYSCLK 49.152 MHz on G0 via `CFG_SYSCLK_HZ` if
   achievable). Check MCK = 256 x Fs.
4. Half/full callbacks: `dma_on_event(I2S_I2S2_TX_DMA, 2u, on_half)`: events at
   Fs / 256 per half; write the other half and listen for glitches. Check
   `i2s_remaining()` runs from n to 0 and wraps.
5. One pass (`i2s_start(..., 0u)` then `i2s_wait`): the last sample is sent, then
   WS/CK stop; repeat 100 times; no leftover/duplicated sample. Hardware checks
   the shutdown sequences: F4/G0 TXE then BSY then I2SE=0; G5 TXC, `CSUSP`, wait
   `SUSP`, SPE=0 (`i2s_v2.c`; not compared with the HAL's abort path).
6. Master RX with the loop SD to SD of a second board (the TX of item 1 on
   another, or the DAC's codec). Check sample order (left first), no
   channel swap after stop/start cycles (restart must begin on a left word).
7. Target RX / TX with another board as master (the item 1 board): slave starts
   while the master is already running. RM warns the slave must be enabled
   before the master's clock/WS (F4 RM0368 I2S slave enable rules); verify the
   channel alignment survives enabling the target in the middle of a frame and
   whether `i2s_start` must wait for WS (open: not done).
8. G071: SPI1 and I2S1 share the interrupt and DMA lines: confirm that using only I2S
   is unaffected by the SPI IRQ weak handler (`SPI1_IRQHandler`).
9. F401 PLLI2S: measure CK with the analyser at a non-default setup
   (`CFG_I2S_PLL_N=127u CFG_I2S_PLL_R=3u`, 44.1 kHz): expect 44.097 kHz.
   `chip_i2s_pll_start()` also writes PLLM/PLLSRC when `CLK_USE_PLL == 0`: test
   `CFG_SYSCLK_HZ` = HSI/HSE (no main PLL) as well as 84 MHz.
10. TrustZone is not relevant (no I2S on the L552); on the G564 with TZ, the DMA
    interrupt of a handler must be in `CFG_TZ_NS_IRQS`.

Unverified assumptions:
- DMA routes for I2S are the SPI ones (same request lines per ST's LL/RM tables: F4
  SPI2 stream 3/4 channel 0; G0 SPI1 requests 16/17; G5 GPDMA SPI1/2 requests 6..9).
  No new route was invented.
- G0 `RCC_CCIPR.I2S1SEL` (bits 15:14, 00 = SYSCLK) is cleared by the clock enable
  (header name taken from `stm32g071xx.h`); the G0B1 uses `CCIPR2`.
- The F401 `PLLI2SCFGR` has only N and R (no PLLI2SM/Q): header check only. VCO
  limit 192..432 MHz is taken from `CHIP_VCO_MIN`; the I2S clock maximum is not
  asserted.
- G5: I2S kernel clock equals the SPI kernel clock (bus clock by default), taken
  from the existing `SPI_*_CLK_HZ`; `RCC_CCIPR3` not touched.
- G5 master `AFCNTR` (pins driven while SPE = 0) is copied from `spi_v3.c`; the HAL
  has it as an optional "IO keep state"; untested with I2S.
- Divider limits: the driver requires `2 x I2SDIV + ODD >= 4` (I2SDIV >= 2), the
  stricter F4/G0 rule; the G5 HAL allows I2SDIV = 1 with ODD = 0 or I2SDIV = 0.
- F4/G0 24/32-bit samples: the data register is 16 bits, DMA moves two half-words
  in memory order, and ST's HAL expects the high half first. The API therefore
  asks for `buf[i] = I2S_WORD(sample)` (swaps the halves on F4/G0, identity on G5).
  Check on the analyser that a known 32-bit value (0x12345678) appears MSB first
  on SD, in both slot positions, and RX returns it through `I2S_WORD`. Where the 24
  bits sit in the word (F4/G0: RM text not read; G5: "right aligned" per
  `LL_I2S_DATA_FORMAT_24_BIT`) must be measured too.
- Overrun/underrun are not reported or handled; the I2S interrupts are not used.
- PCM standards, full duplex (I2S2ext on F4, G5 full-duplex mode) not implemented.

## 4. Errata and manuals not compared (open)

- F4 (ES0287) I2S/SPI errata, F0 (ES0219 2.10.3 already noted for SPI SCK speed),
  G0 (ES0418), G5 (ES0560/ES0610 equivalents), L5 (ES0448): any SPI slave or I2S
  workaround. In particular the known F4 errata about I2S in slave mode with
  `WS` and the data hold/ DMA TX/RX synchronisation, and the F0 SPI slave TXE
  behaviour, are from memory and not checked.
- The reference manuals for SPI target-mode preload timing (when the first byte
  must be in the data register) and for the I2S enable order of a target.
