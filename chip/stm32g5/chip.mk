# STM32G5 (Cortex-M33, TrustZone-capable). New "HAL2" family: ST ships its
# CMSIS headers in the stm32g5xx-dfp repo, not in a cmsis-device-g5 repo.
VENDOR_DEVICE_REPO := stm32g5xx-dfp
CHIP_C_SRCS        := rcc.c
DRIVER_SRCS        := drivers/gpio_v2.c drivers/pins.c drivers/console.c \
                      drivers/uart.c drivers/tim.c drivers/iwdg.c drivers/power.c drivers/dma.c drivers/dma_v3.c drivers/flash.c drivers/flash_v4.c \
                      drivers/exti_v2.c drivers/spi_v3.c drivers/spi_irq.c drivers/i2s_v2.c drivers/i2c_v2.c drivers/adc_v3.c drivers/usb_fs.c drivers/crc_v2.c drivers/rng.c drivers/dac.c drivers/rtc.c drivers/hash.c drivers/aes.c

# TrustZone: chip/stm32g5/tz.c (GTZC MPCBB SECCFGR[]), TZEN in FLASH_OPTSR2.
TZ_CAPABLE    := 1
FLASH_BASE_NS ?= 0x08000000
FLASH_BASE_S  ?= 0x0C000000
RAM_BASE_NS   ?= 0x20000000
RAM_BASE_S    ?= 0x30000000
