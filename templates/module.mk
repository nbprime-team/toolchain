# toolchain/templates/module.mk -- build a runtime-loaded module (NBL2 container).
#
# An application's whole Makefile becomes:
#
#     MODULE  := nbtext
#     ENTRIES := nbtext_version nbtext_bind nbtext_open ...
#     FT_SRCS := base/ftbase sfnt/sfnt ...
#     include ../module.mk
#
# `make` produces build/<module>.nbl, which is copied INTO an application
# folder (the loader finds it there by bare name).  `make pack` prints what the
# container ended up containing.
#
# The two things that make this a MODULE rather than a library archive:
#
#   * it is linked at address 0 with no start-up code, so nothing in it knows
#     where it will live;
#   * every entry point is a GC root (-u) because the caller reaches them by
#     offset through the header, not by symbol -- without -u the linker would
#     throw them all away as unreferenced.
#
# FreeType is compiled here rather than vendored as an archive so the same
# calculator build config in nb-markdown/third_party/freetype/nmarkdown is
# used: one source of truth for what is trimmed.

# 自定位：本文件在 <repo>/toolchain/templates/ 下，SDK 就是它的上一级。
# 调用方的 Makefile 无论在哪一层，都不用再写相对路径。
TEMPLATES := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
SDK    ?= $(TEMPLATES)/..
FT     ?= $(if $(wildcard $(CURDIR)/freetype),$(CURDIR)/freetype,$(SDK)/../nb-freetype/freetype)
ARMCC  := $(SDK)/armtc-tools/arm-none-eabi-gcc
PYTHON ?= python3

MODULE  ?= $(notdir $(CURDIR))
LDSCRIPT := $(TEMPLATES)/module.ld
OUT     := build
ELF     := $(OUT)/$(MODULE).elf
NSO     := $(OUT)/$(MODULE).nbl

SRCS    ?= $(MODULE).c
ENTRIES ?=
FT_SRCS ?=
LIBS    ?=
API_VERSION ?= 0x10000

ARCH    := -mcpu=arm926ej-s -marm -mfloat-abi=soft
# FT_INC_FIRST lets a module put its own FreeType config directory ahead of the
# vendored one: <ft2build.h> is found by include order, not by name.
#
# CFLAGS is set with `:=` and not `?=`: an inherited $CFLAGS from the
# environment would otherwise replace the whole arch/freestanding set, and the
# symptom is a module three times too big that still links.  Modules append
# their own -D/-I with `CFLAGS += ...` after including this file.
FT_INC_FIRST ?=
CFLAGS  := $(FT_INC_FIRST) $(ARCH) -Os -std=c99 -ffreestanding -fno-pic \
           -fno-builtin -fno-stack-protector -fno-unwind-tables \
           -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections \
           -Wall -I$(FT)/nmarkdown -I$(FT)/include -DFT2_BUILD_LIBRARY \
           $(CFLAGS_EXTRA)

# -u for every entry point: they are called by index, never by symbol.
UNDEFS  := $(foreach e,$(ENTRIES),-Wl,--undefined=$(e))
LDFLAGS ?= -nostdlib -nostartfiles -Wl,--emit-relocs -Wl,--gc-sections \
           -Wl,-e,$(firstword $(ENTRIES)) \
           -Wl,-T,$(LDSCRIPT) $(UNDEFS)
LDLIBS  ?= -lgcc

FT_OBJ  := $(addprefix $(OUT)/ft/,$(FT_SRCS:=.o))
OBJ     := $(addprefix $(OUT)/,$(patsubst %.S,%.o,$(patsubst %.c,%.o,$(SRCS))))

.PHONY: all pack clean size

all: $(NSO)

$(OUT):
	@mkdir -p $@

$(OUT)/ft/%.o: $(FT)/src/%.c | $(OUT)
	@mkdir -p $(dir $@)
	$(ARMCC) $(CFLAGS) -c -o $@ $<

# Where the ABI ledger lives (see toolchain/sdk/docs/MODULE-ABI.md).
# Every module built through this file records its entry table there, and a
# reorder/removal fails the build instead of shipping.
ABI_LEDGER ?= $(SDK)/../toolchain/abi

$(OUT)/%.o: %.c | $(OUT)
	$(ARMCC) $(CFLAGS) -c -o $@ $<

$(OUT)/%.o: %.S | $(OUT)
	$(ARMCC) $(ARCH) -c -o $@ $<

$(ELF): $(OBJ) $(FT_OBJ) $(LDSCRIPT)
	$(ARMCC) $(ARCH) $(LDFLAGS) -o $@ $(OBJ) $(FT_OBJ) $(LIBS) $(LDLIBS)

$(NSO): $(ELF) $(SDK)/tools/nblpack.py
	$(PYTHON) $(SDK)/tools/nblpack.py $(ELF) $@ --version $(API_VERSION) \
	    --entries $(subst $(space),$(comma),$(strip $(ENTRIES))) \
	    $(if $(ABI_LEDGER),--abi-ledger $(ABI_LEDGER))

size: $(ELF)
	$(SDK)/armtc-tools/arm-none-eabi-size -A $(ELF)

pack: $(NSO)
	@ls -l $(NSO)
	@$(PYTHON) -c "d=open('$(NSO)','rb').read(28); import struct; \
print('NBL2 hdr: ver=%#x code=%d bss=@%#x+%d relocs=%d entries=%d' % struct.unpack('<IIIIIII', d)[1:])"

clean:
	rm -rf $(OUT)

comma := ,
space := $(subst ,, )
