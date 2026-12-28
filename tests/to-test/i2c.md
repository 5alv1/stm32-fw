# I2C background transfers, DMA and target mode: what needs hardware

Everything below is built by `tools/selfcheck.sh` and exercised by
`tests/host/test_i2c_async.c` (flags set by the test, driver run natively), but
**nothing has run on a chip**. Sources the code was compared with (no hardware):
ST's HAL `stm32{f0,l5,g0,f4}xx_hal_i2c.c` and `stm32g5xx-drivers/hal/stm32g5xx_hal_i2c.c`
(`I2C_Master_ISR_IT/_DMA`, `I2C_ITMasterCplt`, `I2C_Slave_ISR_IT`, `I2C_ITAddrCplt`,
`I2C_ITSlaveCplt`; F4: `HAL_I2C_EV_IRQHandler`, `I2C_Master_ADDR`,
`I2C_MasterReceive_RXNE/_BTF`, `I2C_Slave_*`, `I2C_DMAXferCplt`), the DMA request
numbers in ST's `*_ll_dmamux.h` / `stm32g5xx_ll_dma.h`, and the ES0219 errata
already cited in `drivers/i2c_v2.c`. Reference manuals and errata sheets were not
re-read for this change.

## Setup that covers most tests

**One board, two controllers** (no extra hardware): wire I2C1 SCL/SDA to I2C2
SCL/SDA (two jumpers), 4.7 kOhm pull-ups to 3V3 on both lines. I2C1 is the master,
I2C2 the target at 0x42. Add both controllers' pins to `BOARD_PINS` (AF, OD). The
F030R8 has I2C1 on PB6/PB7 or PB8/PB9 (AF1) and I2C2 on PB10/PB11 (AF1); the L552
and G564 pins have to be read from the datasheet (AF4 on the L5, G5 from the DFP
`Descriptors/pinout`). I did not verify these pins.

**Two boards**: F030R8 master against the L552 target (or the reverse), common
ground, pull-ups on SDA/SCL.

**A real device** (any 24C02 EEPROM at 0x50, or an MPU-6050/BMP280): for the NACK and
register-read cases.

Boards: NUCLEO-F030R8 (v2, no TrustZone), NUCLEO-L552ZE-Q with TZEN=1 (v2, split
event/error lines, TrustZone), NUCLEO-G564RE (v2, GPDMA). The F401RE (v1 block) only
if one is at hand: its code is the least certain.

## Tests

For each: enable with `i2c_irq_enable(I2C_I2C1, 2u)` after `i2c_init`; in a TZ build
add `I2C_I2C1_IRQN`, `I2C_I2C1_ER_IRQN` (and the I2C2 ones) to `CFG_TZ_NS_IRQS`.

| # | Test | Expected |
|---|---|---|
| 1 | `i2c_write_it` of 1, 2, 255, 256, 600 bytes to the I2C2 target (it stores into a buffer) | `done` with `FW_OK`, count = length, bytes identical at the target |
| 2 | `i2c_read_it` of 1, 2, 3, 255, 256, 600 bytes from the target | `FW_OK`, data identical. **On the F030: 256 and 600 first**, they use the 1-byte reload workaround (see assumptions) |
| 3 | `i2c_write_read_it` (register pointer, then read 6) | one repeated START (scope/analyser), no STOP in between, data correct |
| 4 | `i2c_write_it(i2c, 0x7F, ...)` (nobody there) and a probe with `len` 0 | `FW_ERR_NACK` from `done`, count 0, bus free afterwards (SDA/SCL high), the next transfer works |
| 5 | NACK in the middle: target buffer of 2, master writes 4 | target NACKs byte 3: `FW_ERR_NACK`, count 2 |
| 6 | Same as 1, 2, 3 with `i2c_write_dma`, `i2c_read_dma`, `i2c_write_read_dma` (name the routes in `CFG_DMA_USES`) | as the interrupt versions; no `FW_ERR_BUSY` from a following start in `done` |
| 7 | DMA 300 and 600 bytes (reload with DMA) | data identical; see assumption 4 |
| 8 | Start a second transfer while one runs; call `i2c_write` meanwhile | `FW_ERR_BUSY` both, the running one unaffected |
| 9 | Unplug SCL (or hold it low) during a transfer; `i2c_wait` | `FW_ERR_TIMEOUT` after about `CFG_IO_TIMEOUT_MS`, the controller works again after `i2c_abort` / the wait's own abort |
| 10 | Chain: `done` starts the next transfer, 1000 times | no `FW_ERR_BUSY`, no stuck state (F4: STOP wait in `done` path) |
| 11 | Target: master `i2c_write` 1..4 bytes | `WRITE_REQ`, `WRITE_DONE` with the count; extra bytes beyond a buffer of 2: NACKed (master sees `FW_ERR_NACK`), `i2c_target_lost` counts |
| 12 | Target: master `i2c_write_read` (pointer, read 4) | `WRITE_REQ`, `WRITE_DONE(1)`, `READ_REQ`, `READ_DONE(4)` in order; data correct |
| 13 | Target: master reads more than the buffer holds | the surplus bytes are 0xFF, `i2c_target_lost` counts them, no hang |
| 14 | Target: master write with no buffer given at `WRITE_REQ` | first byte NACKed (assumption 1) |
| 15 | Target and master on the same controller (blocking `i2c_write` while the address is enabled, a background transfer between two target transactions) | all work; the blocking call returns `FW_ERR_BUSY` only during a target transaction |
| 16 | Repeat 1, 2, 6, 11, 12 on the L552 with TZEN=1 (non-secure image) and the interrupts in `CFG_TZ_NS_IRQS` | as above; without the list the build must fail (already tested) |
| 17 | Scope: SCL frequency of the background transfers equals that of the blocking calls | same TIMINGR, so identical |
| 18 | `i2c_bus_recover`: reset the master in the middle of a long read of 0x00 bytes (SDA held low), then `i2c_init` with the pins | SDA free, STOP on the analyser, the next transfer works; the pins are AF again |

## Unverified assumptions (check these first if something fails)

1. **Slave NACK bit** (`CR2.NACK` set before `ADDRCF`, to refuse the first byte of a
   write with no buffer; set after the last byte that fits, to refuse the next).
   Written from the reference manual wording as remembered, not read again; ST's HAL
   instead stops listening after one transaction. If the first byte is acked anyway,
   it only counts in `i2c_target_lost`.
2. **Slave transmitter**: `flush_txdr` at the address match (`ISR.TXE` written so that
   TXIS comes for the first byte) is the HAL's `I2C_Flush_TXDR`, used there at the
   end, not at the start, of a transaction. Check that the first byte is not 0 or stale.
3. **Slave errors**: `BERR` and `ARLO` are cleared and ignored in target mode (the HAL
   reports them); `OVR`/`UDR` cannot occur with clock stretching on (never disabled).
4. **DMA with RELOAD (v2)**: one DMA transfer covers the whole phase and `DMAEN` stays
   on across `TCR`; ST's HAL re-arms DMA per 255-byte chunk. If a >255-byte DMA
   transfer stalls or corrupts, that is the cause. The 65535-byte limit is the DMA
   count register's.
5. **F030 reads >255 bytes**: the background path follows ST's F0 HAL (1-byte
   reloads while more than 255 remain, "Errata workaround 170323") while the blocking
   path uses its own detection of ES0219 2.8.7. Both should pass test 2; compare if not.
6. **Write-read with DMA** (v2): `TXDMAEN` is cleared at `TC`, then the RX DMA starts
   before the repeated START; assumes no request is pending at that moment.
7. **DMA errors are not reported** on F0/G0/L5/G5 (no DMA interrupt is used there);
   such a transfer ends in `i2c_wait`'s timeout.
8. **DMA routes**: G0 (requests 10..13), L5 (17..20), G5 (GPDMA 12/13, 15/16) are from ST's
   LL headers; the default channel choice (L5 DMA2 ch 7/8, DMA1 ch 8; G5 GPDMA2 ch 4..7;
   G0 sharing with USART2/SPI1) is mine and must be replaced by `CFG_DMA_USES`. **F0
   I2C1** (channels 2/3) is from the F030R8 Cube example `I2C_TwoBoards_ComDMA`;
   **F4 I2C1** (DMA1 stream 6 TX, stream 5 RX, channel 1) is from the Cube F4 Discovery
   example, not a Nucleo-F401RE one. F0/F4 **I2C2** have no route (no ST example found).
9. **F4 (`i2c_v1.c`) is the least certain**: master IT receive/transmit and the DMA end
   (`DMA_EV_DONE` interrupt, STOP set there, as `I2C_DMAXferCplt`) follow the HAL but
   without its sequential-frame options; a spin of up to 50 us waits for the STOP bit
   to clear before `done` runs. The DMA interrupt of a route uses the priority given to
   `i2c_irq_enable`. 2-byte DMA reads (POS+LAST) are the likeliest to be wrong.
10. **F4 target**: ACK is switched off to refuse bytes that do not fit and back on at
    the next address match and STOP; `OAR1` bit 14 is written as 1 as the manual
    requires.
11. **BUSY check**: a background start returns `FW_ERR_BUSY` if `ISR.BUSY`/`SR2.BUSY`
    is set (including right after a foreign master's transfer); it does not wait as
    the blocking calls do.
12. **TrustZone**: only the build check (`FW_CHECK_NS_IRQ`, `tests/tz_irq.c` cases 6, 7)
    was run; whether the secure image really hands the `I2C*_EV/_ER` lines over was
    not run (the generic hand-over check covers the mechanism).
13. **Not covered anywhere**: 10-bit addressing, dual own address, general call,
    SMBus (alert, timeout, PEC), wake-up from Stop by address match, `NOSTRETCH`.
14. **Fuzz model** (`core/fuzz/host/fw_host.c`): background transfers complete in
    the model at `fuzz_irq_i2c` / `i2c_wait` / the first `i2c_busy` poll, a target
    transaction takes its direction from the next stream byte; this is a model, not
    the hardware order.
