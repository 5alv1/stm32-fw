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
FLASH_PAGE     := 0x2000
FLASH_BANK     := 0x40000

# TrustZone split, used only with TZ=1 (requires TZEN=1, see './fw provision-tz').
# Secure flash = first TZ_S_FLASH bytes of bank 1 (8 KB pages), its last
# TZ_NSC bytes hold the secure-gateway veneers. Secure RAM = first TZ_S_RAM
# bytes of SRAM1..3 (here all of SRAM1, so SRAM2/3 are non-secure); a multiple
# of 512, the MPCBB block size.
TZ_S_FLASH ?= 0x10000
TZ_NSC     ?= 0x1000
TZ_S_RAM   ?= 0x8000

# Kept free of code at the end of flash for flash.h: one 8 KB page.
FLASH_STORAGE  ?= 0x2000
