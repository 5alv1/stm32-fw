# stm32-fw: vendor-neutral STM32 build engine.
#
# Usually driven through ./fw, but plain make works too:
#   make BOARD=nucleo_g071rb
#   make BOARD=nucleo_l552ze_q TZ=1        # TrustZone: secure + non-secure images
#   make BOARD=nucleo_f401re TOOLCHAIN=clang
#
# Every variable below can also come from the environment.

ifneq ($(filter 3.% 2.% 1.%,$(MAKE_VERSION)),)
$(error GNU make 4.0 or newer is needed (this is $(MAKE_VERSION)); on macOS: brew install make, then run gmake or ./fw)
endif

BOARD      ?= nucleo_f401re
TOOLCHAIN  ?= gcc
OPT        ?= -Og
BUILD_DIR  ?= build
VENDOR_DIR ?= vendor
V          ?= 0

comma := ,
ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))

ifeq ($(wildcard $(ROOT)/boards/$(BOARD)/board.mk),)
  $(error Unknown BOARD '$(BOARD)'. Available: $(notdir $(wildcard $(ROOT)/boards/*)))
endif

include $(ROOT)/boards/$(BOARD)/board.mk
include $(ROOT)/chip/$(CHIP_FAMILY)/chip.mk
include $(ROOT)/mk/toolchain-$(TOOLCHAIN).mk

ifeq ($(V),0)
  Q := @
  say = @printf '  %-7s %s\n' $(1) $(2)
else
  Q :=
  say =
endif

OUT := $(BUILD_DIR)/$(BOARD)

CMSIS_CORE_INC ?= $(VENDOR_DIR)/CMSIS_6/CMSIS/Core/Include
CMSIS_DEV_INC  ?= $(VENDOR_DIR)/$(VENDOR_DEVICE_REPO)/Include
DEVICE_HEADER_PATH := $(CMSIS_DEV_INC)/$(DEVICE_HEADER)

# Bytes at the end of flash kept free of code, for flash.h (board.mk).
FLASH_STORAGE ?= 0
hex = $(shell printf '0x%X' $$(( $(1) )))

# ---------------------------------------------------------------- flags ----
INCLUDES := -I$(ROOT)/include -I$(ROOT)/chip/$(CHIP_FAMILY) -I$(ROOT)/boards/$(BOARD) \
            -I$(ROOT)/drivers -I$(ROOT)/app -I$(CMSIS_CORE_INC) -I$(CMSIS_DEV_INC)

DEFS := -D$(DEVICE_DEFINE) -DFW_BOARD_$(BOARD) -DFW_DEVICE_HEADER='"$(DEVICE_HEADER)"' \
        -DFW_FLASH_SIZE=$(FLASH_SIZE) -DFW_RAM_SIZE=$(RAM_SIZE) $(BOARD_DEFS) \
        -DFW_FLASH_BASE=$(FLASH_BASE_NS) -DFW_FLASH_STORAGE=$(FLASH_STORAGE)

WARN   := -Wall -Wextra -Wshadow -Wundef -Wstrict-prototypes -Werror=implicit-function-declaration
CFLAGS += $(CPU_FLAGS) $(OPT) -g3 -std=c11 -ffreestanding -ffunction-sections -fdata-sections \
          -fno-common $(WARN) $(INCLUDES) $(DEFS) -MMD -MP $(EXTRA_CFLAGS)
LDFLAGS += $(CPU_FLAGS) -nostdlib -Wl,--gc-sections -Wl,--print-memory-usage $(EXTRA_LDFLAGS)
# binutils 2.39+ warns about a RWX LOAD segment. There is no MMU here, and .data
# holds the code that runs from RAM (.ramfunc), so the warning means nothing.
# Older linkers do not know the option: ask the linker first. GNU ld only: with
# clang the link is lld's, which has neither the warning nor the option (asking
# `clang -Wl,--help` would name the host's GNU ld, not the one used).
ifeq ($(TOOLCHAIN),gcc)
ifneq ($(shell $(CC) -Wl,--help 2>&1 | grep -c -e --no-warn-rwx-segments),0)
LDFLAGS += -Wl,--no-warn-rwx-segments
endif
endif

# ------------------------------------------------------------ libraries ----
# Fetched by './fw lib sync' (the build never touches the network).
LIBS_FILE ?= fw.libs
LIBS_DIR  ?= libs
LIB_TOOL := python3 -I $(ROOT)/tools/libs.py --root $(ROOT) --file $(LIBS_FILE) --dir $(LIBS_DIR) --board $(BOARD) --tz $(if $(filter 1,$(TZ)),1,0)
LIB_MANIFEST := $(wildcard $(abspath $(if $(filter /%,$(LIBS_FILE)),,$(ROOT)/)$(LIBS_FILE)))
ifneq ($(LIB_MANIFEST),)
  LIB_VARS := $(shell $(LIB_TOOL) make-vars)
  ifneq ($(.SHELLSTATUS),0)
    $(error cannot read the library list, see the message above)
  endif
  # inc:/src: go into the non-secure (or only) image, sinc:/ssrc: into the secure one.
  LIB_SRCS  := $(patsubst src:%,%,$(filter src:%,$(LIB_VARS)))
  LIB_SSRCS := $(patsubst ssrc:%,%,$(filter ssrc:%,$(LIB_VARS)))
  LIB_INCS  := $(patsubst inc:%,-I$(ROOT)/%,$(filter inc:%,$(LIB_VARS)))
  LIB_SINCS := $(patsubst sinc:%,-I$(ROOT)/%,$(filter sinc:%,$(LIB_VARS)))
  # With TrustZone each image gets its own libraries' headers (below).
  ifneq ($(TZ),1)
    INCLUDES += $(LIB_INCS)
  endif
endif

# -------------------------------------------------------------- sources ----
CORE_SRCS  := core/startup.c core/support.c core/time.c
# Drivers without registers, the same for every chip.
PORTABLE_SRCS := drivers/usb_core.c drivers/usb_serial.c
CHIP_SRCS  := $(addprefix chip/$(CHIP_FAMILY)/,$(CHIP_C_SRCS)) $(DRIVER_SRCS) $(PORTABLE_SRCS)
BOARD_SRCS := $(wildcard boards/$(BOARD)/*.c)
# app/nonsecure is the application: the only image without TrustZone, the
# non-secure one with TZ=1. app/secure is built with TZ=1 only. app/config.h is
# shared. A source anywhere else would be left out without a word, so refuse it.
STRAY_SRCS := $(patsubst $(ROOT)/%,%,$(wildcard $(ROOT)/app/*.c $(ROOT)/secure/*.c))
ifneq ($(STRAY_SRCS),)
  $(error Move $(STRAY_SRCS) to app/nonsecure/ or app/secure/)
endif
APP_SRCS   ?= $(wildcard app/nonsecure/*.c)
SEC_SRCS   ?= $(wildcard app/secure/*.c)

# ---------------------------------------------------- memory partitioning --
# Single image (no TrustZone, or TZ-capable chip with TZEN=0).
ifeq ($(TZ),1)
  ifneq ($(TZ_CAPABLE),1)
    $(error Board $(BOARD) has no TrustZone support (TZ_CAPABLE != 1))
  endif
  TZ_S_FLASH ?= 0x10000
  TZ_NSC     ?= 0x1000
  TZ_S_RAM   ?= 0x10000
  # A split that does not fit would wrap in the hex() arithmetic below and build.
  ifeq ($(shell [ $$(($(TZ_S_FLASH) + $(FLASH_STORAGE))) -lt $$(($(FLASH_SIZE))) ] && echo ok),)
    $(error TZ_S_FLASH ($(TZ_S_FLASH)) plus FLASH_STORAGE ($(FLASH_STORAGE)) leaves no flash for the non-secure image)
  endif
  ifeq ($(shell [ $$(($(TZ_NSC))) -le $$(($(TZ_S_FLASH))) ] && echo ok),)
    $(error TZ_NSC ($(TZ_NSC)) is larger than TZ_S_FLASH ($(TZ_S_FLASH)))
  endif
  ifeq ($(shell [ $$(($(TZ_S_RAM))) -lt $$(($(RAM_SIZE))) ] && echo ok),)
    $(error TZ_S_RAM ($(TZ_S_RAM)) leaves no RAM for the non-secure image (RAM_SIZE $(RAM_SIZE)))
  endif
  S_FLASH_ORG  := $(FLASH_BASE_S)
  S_FLASH_LEN  := $(call hex,$(TZ_S_FLASH) - $(TZ_NSC))
  NSC_ORG      := $(call hex,$(FLASH_BASE_S) + $(TZ_S_FLASH) - $(TZ_NSC))
  NS_FLASH_ORG := $(call hex,$(FLASH_BASE_NS) + $(TZ_S_FLASH))
  NS_FLASH_LEN := $(call hex,$(FLASH_SIZE) - $(TZ_S_FLASH) - $(FLASH_STORAGE))
  S_RAM_ORG    := $(RAM_BASE_S)
  NS_RAM_ORG   := $(call hex,$(RAM_BASE_NS) + $(TZ_S_RAM))
  NS_RAM_LEN   := $(call hex,$(RAM_SIZE) - $(TZ_S_RAM))
  TZ_DEFS := -DFW_TZ=1 -DTZ_S_FLASH=$(TZ_S_FLASH) -DTZ_NSC=$(TZ_NSC) -DTZ_S_RAM=$(TZ_S_RAM) \
             -DTZ_NS_FLASH_ORG=$(NS_FLASH_ORG) -DTZ_NS_FLASH_LEN=$(NS_FLASH_LEN) \
             -DTZ_NS_RAM_ORG=$(NS_RAM_ORG) -DTZ_NS_RAM_LEN=$(NS_RAM_LEN) -DTZ_NSC_ORG=$(NSC_ORG)
  IMAGES := secure nonsecure
else
  IMAGES := app
endif

# ------------------------------------------------------- image template ----
# $(1) image name   $(2) world (ANY|S|NS)   $(3) sources
# $(4) extra cflags $(5) linker -D flags    $(6) extra link inputs/flags
define IMAGE
$(1)_DIR  := $(OUT)/$(1)
# vectors.o stays last: weak handlers in drivers must win over its weak aliases.
$(1)_OBJS := $$(addprefix $$($(1)_DIR)/,$$(patsubst %.c,%.o,$(3))) $$($(1)_DIR)/vectors.o
$(1)_ELF  := $(OUT)/$(1).elf
$(1)_CFLAGS := $(CFLAGS) -DFW_WORLD=FW_WORLD_$(2) $(4)

# .flags changes only when a flag, the toolchain, the TrustZone split, the device
# header or the list of objects does, so that what was built from another
# configuration (or with a source file that is gone) is rebuilt.
$$($(1)_DIR)/.flags: FORCE
	$$(shell mkdir -p $$(@D))$$(file >$$@.new,$$(CC) $$($(1)_CFLAGS) $(LDFLAGS) $(5) $(DEVICE_HEADER_PATH) $$($(1)_OBJS))
	@cmp -s $$@.new $$@ || cp $$@.new $$@

$$($(1)_DIR)/%.o: $(ROOT)/%.c $$($(1)_DIR)/.flags | vendor-check libs-check
	$$(call say,CC,$$<)
	@mkdir -p $$(@D)
	$(Q)$$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/vectors.c: $(ROOT)/tools/gen_vectors.py $(DEVICE_HEADER_PATH) $$($(1)_DIR)/.flags | vendor-check
	$$(call say,GEN,$$@)
	@mkdir -p $$(@D)
	$(Q)python3 -I $(ROOT)/tools/gen_vectors.py $(DEVICE_HEADER_PATH) $$@

$$($(1)_DIR)/vectors.o: $$($(1)_DIR)/vectors.c $$($(1)_DIR)/.flags
	$$(call say,CC,$$<)
	$(Q)$$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/link.ld: $(ROOT)/core/link.ld.in $(ROOT)/boards/$(BOARD)/board.mk $$($(1)_DIR)/.flags
	$$(call say,LDS,$$@)
	@mkdir -p $$(@D)
	$(Q)$$(CC) -E -P -x c $(5) $$< -o $$@

$$($(1)_ELF): $$($(1)_OBJS) $$($(1)_DIR)/link.ld $$($(1)_DIR)/.flags $(7) $(LIB_MANIFEST) | libs-check
	$$(call say,LD,$$@)
	$(Q)$$(CC) $(LDFLAGS) -T$$($(1)_DIR)/link.ld -Wl,-Map=$(OUT)/$(1).map $$($(1)_OBJS) $(6) $(LDLIBS) -o $$@
	$(Q)$$(OBJCOPY) -O ihex $$@ $(OUT)/$(1).hex
	$(Q)$$(OBJCOPY) -O binary $$@ $(OUT)/$(1).bin
	$(Q)$$(SIZE) $$@

-include $$($(1)_OBJS:.o=.d)
endef

ifeq ($(TZ),1)
  SEC_IMPLIB := $(OUT)/secure_nsc.o
  $(eval $(call IMAGE,secure,S,$(CORE_SRCS) $(CHIP_SRCS) $(BOARD_SRCS) $(SEC_SRCS) $(LIB_SSRCS) core/tz_m33.c chip/$(CHIP_FAMILY)/tz.c,\
      -mcmse $(TZ_DEFS) $(LIB_SINCS),\
      -DFLASH_ORG=$(S_FLASH_ORG) -DFLASH_LEN=$(S_FLASH_LEN) -DRAM_ORG=$(S_RAM_ORG) -DRAM_LEN=$(TZ_S_RAM) \
      -DNSC_ORG=$(NSC_ORG) -DNSC_LEN=$(TZ_NSC),\
      -Wl$(comma)--cmse-implib -Wl$(comma)--out-implib=$(SEC_IMPLIB) \
      -Wl$(comma)--section-start=.gnu.sgstubs=$(NSC_ORG),))
  $(eval $(call IMAGE,nonsecure,NS,$(CORE_SRCS) $(CHIP_SRCS) $(BOARD_SRCS) $(APP_SRCS) $(LIB_SRCS),\
      $(TZ_DEFS) $(LIB_INCS),\
      -DFLASH_ORG=$(NS_FLASH_ORG) -DFLASH_LEN=$(NS_FLASH_LEN) -DRAM_ORG=$(NS_RAM_ORG) -DRAM_LEN=$(NS_RAM_LEN),\
      $(SEC_IMPLIB),$(secure_ELF)))
  # The import library is a by-product of linking the secure image.
  $(SEC_IMPLIB): $(secure_ELF)
  # Programmers write flash through its non-secure alias: same bytes, shifted.
  $(OUT)/secure_phys.hex: $(secure_ELF)
	$(call say,HEX,$@)
	$(Q)python3 -I $(ROOT)/tools/hex_rebase.py $(OUT)/secure.hex $@ -$(call hex,$(FLASH_BASE_S) - $(FLASH_BASE_NS))
  EXTRA_OUTPUTS := $(OUT)/secure_phys.hex
else
  $(eval $(call IMAGE,app,ANY,$(CORE_SRCS) $(CHIP_SRCS) $(BOARD_SRCS) $(APP_SRCS) $(LIB_SRCS),,\
      -DFLASH_ORG=$(FLASH_BASE_NS) -DFLASH_LEN=$(call hex,$(FLASH_SIZE) - $(FLASH_STORAGE)) -DRAM_ORG=$(RAM_BASE_NS) -DRAM_LEN=$(RAM_SIZE),,))
endif

# -------------------------------------------------------------- targets ----
# -Wno-overflow, -Wno-constant-conversion (clang): the headers' UL masks are 64 bits wide there.
# Driver logic on the PC: each tests/host/test_*.c runs this board's real
# drivers against memory at the peripherals' addresses (tests/host/sim.h).
HOSTCC ?= cc
HOST_TESTS := $(basename $(notdir $(wildcard $(ROOT)/tests/host/test_*.c)))
HOST_FLAGS = -std=c11 -D_DEFAULT_SOURCE -DFW_DMA_IGNORE_USES -DCFG_FLASH_TIMEOUT_MS=20u -g -Wall -Wextra -Wshadow -Wno-overflow -Wno-constant-conversion $(HOST_PLAT) -include $(ROOT)/tests/host/host_cmsis.h \
    $(filter-out -I$(CMSIS_CORE_INC) -I$(CMSIS_DEV_INC),$(INCLUDES)) \
    -isystem $(CMSIS_CORE_INC) -isystem $(CMSIS_DEV_INC) -I$(ROOT)/tests/host $(DEFS) $(EXTRA_CFLAGS)

# Platform options of the host programs. They are in HOST_FLAGS too, so that
# clangd (fw compdb, host-flags) sees what the compiler sees.
# macOS has Mach-O's ld: no --defsym (sim.c defines _image_end in assembler). The
# simulated flash and peripherals sit at the chip's low addresses, which an arm64
# process cannot map (the kernel needs a 4 GB page zero there), so the tests are
# built for x86_64 and run under Rosetta (softwareupdate --install-rosetta) with
# a small page zero. ucontext.h (wlog.h) wants _XOPEN_SOURCE.
ifeq ($(shell uname -s),Darwin)
HOST_PLAT = -arch x86_64 -D_XOPEN_SOURCE=600 -D_DARWIN_C_SOURCE
HOST_LINK = -Wl,-no_pie -Wl,-w -Wl,-dead_strip -Wl,-pagezero_size,0x4000 -Wl,-image_base,0x70000000
else
HOST_PLAT =
HOST_LINK = -no-pie -Wl,-Ttext-segment=0x70000000 -Wl,--gc-sections -Wl,--defsym=_image_end=0x08004100
endif

# The programs are linked high so that the randomised heap cannot land on the
# simulated flash or peripherals.
host-test: vendor-check
	@mkdir -p $(OUT)/host
	$(Q)for t in $(HOST_TESTS); do \
	    dcd="$(addprefix $(ROOT)/,$(filter drivers/usb_%,$(DRIVER_SRCS)))"; \
	    case $$t in test_usb) dcd= ;; esac; \
	    $(HOSTCC) $(HOST_FLAGS) $(HOST_LINK) -fsanitize=undefined -fno-sanitize-recover \
	        -ffunction-sections $(ROOT)/tests/host/$$t.c $(ROOT)/tests/host/sim.c \
	        $(addprefix $(ROOT)/,$(filter-out drivers/usb_%,$(DRIVER_SRCS)) $(PORTABLE_SRCS)) $$dcd -o $(OUT)/host/$$t && $(OUT)/host/$$t || exit 1; \
	done

host-flags:
	@echo $(HOSTCC) $(subst ",\",$(HOST_FLAGS))

.PHONY: host-test host-flags FORCE
FORCE:
.PHONY: all clean distclean vendor vendor-check libs-check info format
.DEFAULT_GOAL := all

all: $(foreach i,$(IMAGES),$($(i)_ELF)) $(EXTRA_OUTPUTS)

# Machine-readable build description, consumed by ./fw (flash/debug/monitor).
info:
	@echo "BOARD=$(BOARD)"
	@echo "CHIP_FAMILY=$(CHIP_FAMILY)"
	@echo "IMAGES=$(IMAGES)"
	@echo "DEVICE_HEADER=$(DEVICE_HEADER)"
	@echo "OUT=$(OUT)"
	@echo "TZ=$(if $(filter 1,$(TZ)),1,0)"
	@echo "TZ_CAPABLE=$(TZ_CAPABLE)"
	@echo "OPENOCD_TARGET=$(OPENOCD_TARGET)"
	@echo "PROBERS_CHIP=$(PROBERS_CHIP)"
	@echo "FLASH_BASE_NS=$(FLASH_BASE_NS)"
	@echo "FLASH_BASE_S=$(FLASH_BASE_S)"
	@echo "TZ_S_FLASH=$(TZ_S_FLASH)"
	@echo "FLASH_PAGE=$(FLASH_PAGE)"
	@echo "FLASH_BANK=$(FLASH_BANK)"

clean:
	rm -rf $(OUT)

distclean:
	rm -rf $(BUILD_DIR)

vendor:
	@$(ROOT)/tools/fetch_vendor.sh $(VENDOR_DIR) $(VENDOR_DEVICE_REPO)

libs-check:
	$(if $(LIB_MANIFEST),@$(LIB_TOOL) check)

vendor-check:
	@test -f $(DEVICE_HEADER_PATH) || { \
	  echo "error: $(DEVICE_HEADER_PATH) not found."; \
	  echo "       run './fw vendor' (or 'make vendor BOARD=$(BOARD)'), or set VENDOR_DIR."; exit 1; }

format:
	@command -v clang-format >/dev/null || { echo "clang-format not installed"; exit 1; }
	find app core chip drivers include boards tests -name '*.[ch]' | xargs clang-format -i
