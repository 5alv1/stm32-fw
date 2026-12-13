VENDOR_DEVICE_REPO := cmsis-device-f0
CHIP_C_SRCS        := rcc.c
DRIVER_SRCS        := drivers/gpio_v2.c drivers/pins.c drivers/console.c

FLASH_BASE_NS ?= 0x08000000
RAM_BASE_NS   ?= 0x20000000
