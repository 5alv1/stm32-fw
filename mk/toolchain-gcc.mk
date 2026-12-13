# GNU Arm toolchain. Point ARM_GCC_PREFIX at a toolchain that is not on PATH,
# e.g. ARM_GCC_PREFIX=/opt/arm-gnu/bin/arm-none-eabi-
ARM_GCC_PREFIX ?= arm-none-eabi-

CC      := $(ARM_GCC_PREFIX)gcc
OBJCOPY := $(ARM_GCC_PREFIX)objcopy
SIZE    := $(ARM_GCC_PREFIX)size

# libgcc supplies software division and similar helpers on Cortex-M0/M0+.
LDLIBS  += -lgcc
LDFLAGS += -nostartfiles
