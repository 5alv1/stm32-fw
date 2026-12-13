# NUCLEO-G071RB (example port): STM32G071RBT6, Cortex-M0+, 128 KB / 36 KB.
CHIP_FAMILY    := stm32g0
DEVICE_DEFINE  := STM32G071xx
DEVICE_HEADER  := stm32g071xx.h
CPU_FLAGS      := -mcpu=cortex-m0plus -mthumb -mfloat-abi=soft
FLASH_SIZE     := 0x20000
RAM_SIZE       := 0x9000
OPENOCD_TARGET := target/stm32g0x.cfg
PROBERS_CHIP   := STM32G071RBTx

# Kept free of code at the end of flash for flash.h: one 2 KB page.
FLASH_STORAGE  ?= 0x800
