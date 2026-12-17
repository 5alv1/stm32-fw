# Low-power modes

`power.h`

| Function | CPU | Clocks | RAM and registers | Ends with |
|---|---|---|---|---|
| `pwr_sleep()` | halted | running | kept | any interrupt |
| `pwr_stop()` | off | stopped | kept | an EXTI (pin) interrupt |
| `pwr_standby(pins)` | off | stopped | lost | a wake-up pin or reset |

```c
console_puts("sleeping\n");
console_flush();               /* or the message is cut off */
pwr_stop();                    /* returns after the button interrupt */
```

## Stop

Set up what should wake the chip first, normally
[`gpio_irq_enable`](interrupts.md). `pwr_stop` returns after the clocks have
been set up again, and the handler of the waking interrupt runs as it returns.
If an enabled interrupt is already pending, the chip does not stop: the call
sets the clocks up again and returns at once. An RTC wake-up that has run out
while its interrupt is not enabled (one armed before a reset) is cleared first,
because the reference manuals say its flag alone can keep the chip from
stopping.

To sleep only while there is nothing to do, check with interrupts masked, or an
event that arrives between the check and the sleep is slept through:

```c
__disable_irq();
if (!button_pressed) {
    pwr_stop();
}
__enable_irq();
```

- `millis()` stands still during Stop, and so do timers and UARTs: bytes
  received meanwhile are lost.
- The independent watchdog keeps running and will reset the chip.
- L552 and G564: entering Stop switches HSI48 off (`HSI48ON` is cleared by
  hardware) and `clock_init` does not switch it back on. `rng_read` does it for
  itself. [USB](usb.md) does not: see there.
- Not available in a TrustZone non-secure image.
- A debugger usually loses the connection while the chip is stopped.

The mode used is Stop with the low-power regulator on F0 and F4, Stop 1 on G0,
Stop 2 on L5 and Stop on G5. On the F0 the wait itself runs from RAM: code
fetched from flash right after the wake-up could arrive corrupted.

A debugger can keep the clocks running in Stop and Standby (OpenOCD's F0
and L5 scripts set `DBGMCU_CR` to do so, until power is removed): test low-power code
with that cleared, or it passes when it would not on its own.

`pwr_stop` clears the wake-up and standby flags (on F0, G0, L5 and F4
`CWUF` and `CSBF`), so `pwr_woke_from_standby()` called after a `pwr_stop` returns
false even if the chip woke from Standby before. Read it once, at the start of
`main`.

L5, Stop 2: ES0448 2.2.2 (PA15 pull-up on with UCPD dead battery, extra current;
workaround `PWR_CR3.UCPD_DBDIS`) applies to silicon revision A (0x1000) only.
The owner's chip is revision Z (`DBGMCU_IDCODE` 0x20016472, REV_ID 0x2001),
which the table marks as not affected, so the code does not set the bit.

The G5 wakes on the 64 MHz HSI, so `pwr_stop` raises the flash wait states to at
least two before stopping; `clock_init` sets the final value.

## Standby

```c
if (pwr_woke_from_standby()) {
    /* woken by a pin, not powered on */
}
pwr_standby(PWR_WKUP(1));      /* does not return */
```

Waking restarts the program from reset, with RAM cleared. `PWR_WKUP(n)` selects
pin `WKUPn`, rising edge; combine several with `|`. Which pad that is, and
whether your board wires anything to it, is in the datasheet. A pin number the
chip does not have fails the build.

`pwr_standby` turns SysTick and every interrupt in the NVIC off first: one left
pending would keep the chip from powering down. None of the wake-up sources
needs them. In a TrustZone non-secure image this covers that image's
interrupts.

The wake-up flag is cleared in the order ST documents for each family. F0 and F4
(errata ES0219 2.1.1, ES0182 2.2.6, ES0287 2.2.4): all wake-up pins off, flags
cleared, the requested pins on again, because a pin held high while the flag is
cleared would mask later edges. L5, G0 and G5 (ES0418 2.2.2): the pins on, then
the flags cleared, since enabling a pin can set its flag by itself. On either,
a pin that is still high when `pwr_standby` is called wakes the chip at once.

For a timed wake-up see [RTC](rtc.md): `rtc_wake_after` before `pwr_stop` or
`pwr_standby`. On F0 and F4 the RTC is masked while the flag is cleared, for the
same reason as the pins; if its wake-up has already run out by then,
`pwr_standby` resets the chip instead of powering down, and
`pwr_woke_from_standby` is false after that reset.

## Useful macros

| Name | Gives |
|---|---|
| `PWR_WKUP(n)` | Mask bit of wake-up pin n |
| `CHIP_WAKEUP_PINS` | Mask of the wake-up pins this chip has |
| `CHIP_PWR_CLEAR_BEFORE_ENABLE` | Defined on F0 and F4: Standby entry clears the flags with the pins off |
