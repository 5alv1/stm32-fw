# NUCLEO-F401RE (example port): STM32F401RET6, Cortex-M4F, 512 KB / 96 KB.
CHIP_FAMILY    := stm32f4
DEVICE_DEFINE  := STM32F401xE
DEVICE_HEADER  := stm32f401xe.h
CPU_FLAGS      := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
FLASH_SIZE     := 0x80000
RAM_SIZE       := 0x18000
BOARD_DEFS     := -DCHIP_SYSCLK_MAX=84000000u -DCHIP_APB1_MAX=42000000u \
                  -DCHIP_APB2_MAX=84000000u -DCHIP_VCO_MIN=192000000u
OPENOCD_TARGET := target/stm32f4x.cfg
PROBERS_CHIP   := STM32F401RETx

# Kept free of code at the end of flash for flash.h: the last sector (128 KB).
FLASH_STORAGE  ?= 0x20000
