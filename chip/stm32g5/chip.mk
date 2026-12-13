# STM32G5 (Cortex-M33, TrustZone-capable). New "HAL2" family: ST ships its
# CMSIS headers in the stm32g5xx-dfp repo, not in a cmsis-device-g5 repo.
VENDOR_DEVICE_REPO := stm32g5xx-dfp
CHIP_C_SRCS        := rcc.c
DRIVER_SRCS        := drivers/gpio_v2.c drivers/pins.c drivers/console.c

# TrustZone partitioning (tz.c, provisioning) is not ported to G5 yet:
# GTZC uses SECCFGR[] in place of the L5's VCTR[], TZEN lives in OPTSR2.
TZ_CAPABLE    := 0
FLASH_BASE_NS ?= 0x08000000
FLASH_BASE_S  ?= 0x0C000000
RAM_BASE_NS   ?= 0x20000000
RAM_BASE_S    ?= 0x30000000
