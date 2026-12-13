# NUCLEO-F030R8 (MB1136): STM32F030R8T6, Cortex-M0, 64 KB flash, 8 KB RAM.
CHIP_FAMILY    := stm32f0
DEVICE_DEFINE  := STM32F030x8
DEVICE_HEADER  := stm32f030x8.h
CPU_FLAGS      := -mcpu=cortex-m0 -mthumb -mfloat-abi=soft
FLASH_SIZE     := 0x10000
RAM_SIZE       := 0x2000
OPENOCD_TARGET := target/stm32f0x.cfg
PROBERS_CHIP   := STM32F030R8Tx

# Kept free of code at the end of flash for flash.h: one 1 KB page.
FLASH_STORAGE  ?= 0x400
