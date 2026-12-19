# To test on hardware: DAC triggers and DMA, RTC date alarms

Nothing here has run on a chip. Host tests (`tests/host/test_dma.c`,
`test_rtc.c`) only prove the register writes, in plain memory.

## Compared with ST sources (done)

- TSEL codes (`DAC_TRIG_TIM_*`): `stm32g0xx_ll_dac.h`, `stm32l5xx_ll_dac.h`,
  `stm32g5xx_ll_dac.h` (`LL_DAC_TRIG_*`). The G5 codes differ (TIM6 = 2, not 5).
- DAC DMA requests: `stm32l5xx_ll_dmamux.h` (`LL_DMAMUX_REQ_DAC1_CH1/2` = 7, 8),
  `stm32g0xx_ll_dmamux.h` (8, 9), `stm32g5xx_ll_dma.h`
  (`LL_GPDMA1_REQUEST_DAC1_CH1` = 2; also the DFP's `D44A_DMA.json`).
- DMA enable/underrun flow: `stm32l5xx_hal_dac.c` (`HAL_DACEx`/`HAL_DAC_Start_DMA`,
  `HAL_DAC_Stop_DMA`): DMAEN set, DMA started, channel enabled; stop clears
  DMAEN, channel, DMA.
- Alarm A programming order (ALRAE/ALRAIE off, flag clear, ALRMAR, ALRMASSR,
  enable): `stm32l5xx_hal_rtc.c` `HAL_RTC_SetAlarm_IT`.

## Not compared (no source on this machine) or assumed

1. `dac_set_trigger` switches the channel off while TEN/TSEL change, then back on
   with the 10 us wake-up. I did not find the RM sentence that requires it
   (ST's HAL writes TSEL in `HAL_DAC_ConfigChannel` with the channel not yet
   enabled). It is the safe superset; check whether the output glitches.
2. DMA is started before `DMAEN` is set (HAL sets `DMAEN` first). Assumed
   equivalent because requests only come from triggers.
3. Alarm A: F0/F4 RMs say wait for `ALRAWF` after clearing `ALRAE`; the L5 HAL does
   not and the L5 header has no `ALRAWF`: the code follows that split. RM0438 not
   re-read.
4. F4 alarm: `RTC_Alarm_IRQn` (vector 41, `stm32f401xe.h`) on EXTI line 17, rising
   edge, from memory of RM0368; `chip/stm32f4/chip.h` was not checked against
   the EXTI table. Same for the F030 alarm on EXTI line 17 (already used by
   `rtc_wake_after`, which ran on hardware).
5. G5: RTC secure/non-secure state for alarm A (`RTC_SECCFGR.ALRASEC`) was not
   looked at; CLAUDE.md already says `tz.c` does not release a secured G5 RTC.
6. `power.c` (`drop_unhandled_wakeup`, `pwr_standby_enter` on F0/F4) now also
   handles alarm A as a wake-up source on chips with a wake-up timer. F4: both
   flags/enables are saved and restored around the CWUF clear (ES0219 2.1.1 order).

## Tests

### DAC, software trigger (L552 on PA4, G564 on PA4, G071 on PA4)
- `dac_init(DAC_DAC1,1u); dac_trigger(DAC_DAC1,1u,DAC_TRIG_SOFTWARE);
  dac_write(DAC1,1u,3000u);` measure PA4: unchanged (previous level, 0).
  `dac_trigger_now(DAC1,1u)`: PA4 goes to about 3000/4095 * VDDA (+-50 mV, buffer).
- On L552/G071 repeat on channel 2 (PA5).

### DAC + timer + DMA waveform (L552, 80 and 110 MHz; G564 at 64 MHz HSI)
- 64-sample sine in a `static const uint16_t[64]`, `dac_trigger(.., DAC_TRIG_TIM_TIM6)`,
  `dac_start_dma(.., 1, wave, 64u, DAC_DMA_CIRCULAR)`, then
  `timer_trigger_start(TIM_TIM6, 64000u)`. Expected: 1 kHz sine on PA4 (scope or
  logic analyser with analog), 64 steps per period, no jitter, `dac_dma_underrun()` false.
- Same with `DAC_DMA_ONCE` and 64 samples: one period, then the last value holds;
  `dma_events(DAC_DAC1_CH1_DMA)` has `DMA_EV_DONE`.
- Underrun: `timer_trigger_start(TIM_TIM6, 2000000u)` while a slow DMA user hogs
  the bus, or one trigger source faster than the DMA. Expected: `dac_dma_underrun()`
  true, output frozen; `dac_stop_dma` then `dac_start_dma` resumes.
- Both `CFG_DMA_USES` forms: `X(DAC_DAC1_CH1)` with the console's DMA, and the
  default routes (L5: DMA2 ch7/ch8, G0: DMA1 ch6/ch7, G5: GPDMA2 ch4 as
  chosen in chip.h; defaults overlap other defaults on G0 as before).
- G071: TIM2 and TIM3 sources; check `timer_trigger_start` on TIM_TIM2.
- `timer_trigger_start` sets MMS after the UG: check with a scope that TIM6's
  first TRGO is a full period after the start, not at once.
- G564: confirm the DAC DMA request 2 works on GPDMA2 channel 4 (the DFP lists the
  request on both GPDMA1 and GPDMA2) and that `dac_init`'s HFSEL still matters at 160 MHz+.

### RTC alarm by date
- L552 (TZ, `CFG_TZ_NS_IRQS` has `CHIP_RTC_IRQN`) and F030R8 first; backup trap in
  the memory note (the L552's RTC survives; do not change `CFG_RTC_CLOCK`).
- `rtc_set(2026-12-31 23:59:00); rtc_alarm_at(2027-01-01 00:00:10, 2, h)`. Expected: `h`
  runs 70 s later, +-1 s on LSE, more on LSI; alarm cancels itself (`RTC->CR`
  ALRAE/ALRAIE clear). Month rollover and a 29 February (`2028-02-29`) in the
  window are the cases the day count handles.
- Refusals: past, 1 s ahead, 28 days ahead, 30 February: `FW_ERR_RANGE` and
  nothing armed.
- Stop (L552: only the secure image can enter Stop) and Standby: arm an alarm 20 s
  ahead, `pwr_standby(0)`: reset at that second; `pwr_woke_from_standby()` true;
  `rtc_init()` after it clears the alarm flag (otherwise the next Standby ends at once).
- F030: alarm and `rtc_wake_after` replace each other; `rtc_set` does not move a
  date alarm but moves a wake-up (existing behaviour); an alarm armed 2 s ahead is
  not missed (the 2 s margin replaces the 1 s SSR check of the wake-up).
- Both at once on L552/G071/G564 (and F401 once it has a board with an LSI test):
  `rtc_wake_after(10)` and `rtc_alarm_at(+30 s)` each fire their own handler
  once.
- F401: alarm handled by `RTC_Alarm_IRQHandler`, wake-up by `RTC_WKUP_IRQHandler`;
  verify both vectors reach the handlers.
- G5: first check `RTC_SECCFGR` after reset (see CLAUDE.md open questions) and the
  `ALRMAR` write while `ALRAE` is cleared (L5/G5 have no write flag).
