VENDOR_DEVICE_REPO := cmsis-device-l5
CHIP_C_SRCS       := rcc.c
DRIVER_SRCS       := drivers/gpio_v2.c drivers/pins.c drivers/console.c \
                     drivers/uart.c drivers/tim.c drivers/iwdg.c drivers/power.c drivers/dma.c drivers/dma_v1.c drivers/flash.c drivers/flash_v3.c \
                     drivers/exti_v2.c drivers/spi_v2.c drivers/spi_irq.c drivers/i2c_v2.c drivers/adc_v3.c drivers/usb_fs.c drivers/crc_v2.c drivers/rng.c drivers/dac.c drivers/rtc.c drivers/hash.c

# Cortex-M33 with TrustZone. With TZEN=0 (factory default) only the
# non-secure addresses are used and the chip behaves like any other.
TZ_CAPABLE    := 1
FLASH_BASE_NS ?= 0x08000000
FLASH_BASE_S  ?= 0x0C000000
RAM_BASE_NS   ?= 0x20000000
RAM_BASE_S    ?= 0x30000000
