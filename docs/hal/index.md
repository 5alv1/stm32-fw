# Firmware HAL

The hardware layer of this template: small drivers over ST's CMSIS register
headers, with everything that can be decided at compile time decided there.

Each page ends with the macros that are useful for its topic; the general ones
are in [Basics](basics.md#useful-macros).

| Page | What is in it |
|---|---|
| [Starting a project](getting-started.md) | From a copy of the template to a blinking LED |
| [Basics](basics.md) | The model behind every driver, types, errors, timeouts |
| [Clock and time](time.md) | Clock tree, milliseconds, delays |
| [GPIO](gpio.md) | Pins and the board's pin table |
| [Interrupts](interrupts.md) | Pin interrupts, handlers, priorities |
| [UART and console](uart.md) | Debug console and other serial ports |
| [SPI](spi.md) | SPI controller and target, transfers in the background |
| [I2S](i2s.md) | Audio streams on the SPI's I2S mode (F401, G071, G564) |
| [I2C](i2c.md) | I2C controller |
| [Timers and PWM](timer.md) | Periodic interrupts and PWM outputs |
| [ADC](adc.md) | Analog input |
| [Watchdog](watchdog.md) | Independent watchdog |
| [CRC](crc.md) | CRC-32 in hardware |
| [Random numbers](rng.md) | True random number generator |
| [DAC](dac.md) | Analog output |
| [HASH](hash.md) | SHA-256 and HMAC |
| [AES](aes.md) | AES-GCM and AES-CTR (G564) |
| [RTC](rtc.md) | Date and time, timed wake-up |
| [USB serial port](usb.md) | Serial port over USB (L552, G564, F401) |
| [Writing a USB device](usb-device.md) | Any other USB device: HID, audio, your own protocol, several at once |
| [How USB works](usb-protocol.md) | The USB protocol itself, explained with this device as the example |
| [Low power](power.md) | Sleep, Stop and Standby |
| [Flash storage](flash.md) | Keep data across resets |
| [DMA](dma.md) | Background transfers for UART, SPI and ADC |
| [Fuzzing](fuzzing.md) | Harnesses, on the PC or on the board |
| [TrustZone](trustzone.md) | Secure and non-secure images |

Building, flashing, debugging, libraries and the documentation tools are
described in the repository's `README.md`.

> Which drivers have run on which boards is listed under "Verification status"
> in the repository's `README.md`.

## A first program

```c
#include "clock.h"
#include "console.h"
#include "fw_time.h"
#include "gpio.h"

int main(void)
{
    board_early_init();
    clock_init();    /* not in a TrustZone non-secure image */
    pins_init();     /* the AF pins in BOARD_PINS */
    time_init();     /* millis(), delays, driver timeouts */
    console_init();
    gpio_config(PIN_LED, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);

    console_puts("hello\n");
    for (;;) {
        pin_toggle(PIN_LED);
        delay_ms(500u);
    }
}
```

## Not implemented

Interrupt-driven SPI transfers, SPI target mode, I2S, CAN, AES modes other than GCM and CTR,
and public-key crypto.
