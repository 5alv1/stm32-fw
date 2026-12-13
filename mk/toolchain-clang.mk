# LLVM toolchain (clang + lld). Distro packages are enough: no Arm sysroot is
# needed because the firmware is freestanding and core/support.c supplies the
# few runtime helpers the compiler may call.
LLVM_SUFFIX ?=

CC      := clang$(LLVM_SUFFIX)
OBJCOPY := llvm-objcopy$(LLVM_SUFFIX)
SIZE    := llvm-size$(LLVM_SUFFIX)

CFLAGS  += --target=arm-none-eabi
LDFLAGS += --target=arm-none-eabi -fuse-ld=lld
