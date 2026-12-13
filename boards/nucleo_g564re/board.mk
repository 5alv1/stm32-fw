# NUCLEO-G564RE: STM32G564RET6, Cortex-M33 (TrustZone-capable), 512 KB flash,
# 112 KB SRAM (SRAM1 32 KB + SRAM2 64 KB + SRAM3 16 KB, contiguous).
CHIP_FAMILY    := stm32g5
DEVICE_DEFINE  := STM32G564xx
DEVICE_HEADER  := stm32g564xx.h
CPU_FLAGS      := -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard
FLASH_SIZE     := 0x80000
RAM_SIZE       := 0x1C000
# G5 is brand new (Nov 2026): check that your OpenOCD / probe-rs knows it.
OPENOCD_TARGET := target/stm32g5x.cfg
PROBERS_CHIP   := STM32G564RETx
