VENDOR_DEVICE_REPO := cmsis-device-f4
CHIP_C_SRCS       := rcc.c
DRIVER_SRCS       := drivers/gpio_v2.c drivers/pins.c drivers/console.c \
                     drivers/uart.c drivers/tim.c drivers/iwdg.c drivers/power.c drivers/dma.c drivers/dma_v2.c drivers/flash.c drivers/flash_v2.c \
                     drivers/exti_v1.c drivers/spi_v1.c drivers/spi_irq.c drivers/i2s_v1.c drivers/i2c_v1.c drivers/adc_v2.c drivers/usb_otg.c drivers/crc_v1.c drivers/rtc.c

FLASH_BASE_NS ?= 0x08000000
RAM_BASE_NS   ?= 0x20000000
