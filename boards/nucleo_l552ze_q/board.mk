# NUCLEO-L552ZE-Q (MB1361): STM32L552ZET6Q, Cortex-M33 + TrustZone,
# 512 KB flash (2 x 256 KB banks, 2 KB pages), 256 KB SRAM.
CHIP_FAMILY    := stm32l5
DEVICE_DEFINE  := STM32L552xx
DEVICE_HEADER  := stm32l552xx.h
CPU_FLAGS      := -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard
FLASH_SIZE     := 0x80000
# SRAM1 only. The 64 KB of SRAM2 above it are erased by a backup domain reset,
# which rtc.h does to change the RTC clock: a stack there would go with it.
RAM_SIZE       := 0x30000
FLASH_PAGE     := 0x800
FLASH_BANK     := 0x40000
OPENOCD_TARGET := target/stm32l5x.cfg
PROBERS_CHIP   := STM32L552ZETxQ

# TrustZone split, used only with TZ=1 (requires TZEN=1, see './fw provision-tz').
# Secure flash = first TZ_S_FLASH bytes of bank 1, its last TZ_NSC bytes hold
# the secure-gateway veneers. Secure RAM = first TZ_S_RAM bytes of SRAM1.
TZ_S_FLASH ?= 0x10000
TZ_NSC     ?= 0x1000
TZ_S_RAM   ?= 0x10000

# Kept free of code at the end of flash for flash.h: two 2 KB pages, one if single-bank.
FLASH_STORAGE  ?= 0x1000
