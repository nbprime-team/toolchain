# nbapp.mk -- build an application, get a folder you can drag onto the
# calculator.  No loader code, no metadata, no boilerplate in the app.
#
# An application's whole Makefile is:
#
#     APP := hello
#     SDK ?= ../../toolchain
#     include $(SDK)/templates/nbapp.mk
#
# `make` produces build/hello.hpappdir/ containing main.py, hello.nbe,
# hello.hpapp, hello.hpappprgm and the icon.  `make deploy` copies it into a
# mounted calculator volume (CALC=/path/to/C/DATA).
#
# Overridable: APP / SDK / ARENA / SRCS / CFLAGS / EXTRA_CFLAGS / LDFLAGS /
# CALC / MODULES.
#
# MODULES lists module files (.nbl) that are NOT linked in but copied into the
# application folder, where nb_open() finds them and nb_lib_open() loads them:
#
#     MODULES := ../../../nb-freetype/build/nb-freetype.nbl


SDK     ?= ../../toolchain
# 交叉编译器优先用仓库自带的那份（toolchain/armtc-tools），其次才是 PATH。
# 不要求调用者 export PATH：编译器找不到时的报错会指向应用而不是环境，
# 很难查。
TOOLS   := $(SDK)/armtc-tools
ARMCC   ?= $(if $(wildcard $(TOOLS)/arm-none-eabi-gcc),$(TOOLS)/arm-none-eabi-gcc,arm-none-eabi-gcc)
READELF ?= $(if $(wildcard $(TOOLS)/arm-none-eabi-readelf),$(TOOLS)/arm-none-eabi-readelf,arm-none-eabi-readelf)
OBJCOPY ?= $(if $(wildcard $(TOOLS)/arm-none-eabi-objcopy),$(TOOLS)/arm-none-eabi-objcopy,arm-none-eabi-objcopy)
NM      ?= $(if $(wildcard $(TOOLS)/arm-none-eabi-nm),$(TOOLS)/arm-none-eabi-nm,arm-none-eabi-nm)
PYTHON  ?= python3
APP     ?= my_app

# How much RAM the application reserves for its own heap.  The firmware heap is
# asked ONCE, at startup; everything after that comes from this arena.
ARENA   ?= 49152
LOG     ?= 0
# 输入通道三选一（详见 GUIDE §6）：
#   HOOK=1   装 get_event 钩子：唯一能拿到按键/触摸的通道（会补丁 OS 槽）
#   PEND=1   轮询 GetPendEvent（不装钩子，实测在应用前台拿不到事件）
#   KEYMASK=1 轮询 TestKeyEvent 的掩码（不装钩子，实测恒 0）
# 真机上只有 HOOK=1 可用；另外两个保留给"不改固件"的对照构建。
HOOK    ?= 0
PEND    ?= 0
KEYMASK ?= 0

OUT     := build
ELF     := $(OUT)/$(APP).elf
# 应用映像的规范后缀是 .nbe（nb executable）；模块是 .nbl（nb library）。
# .nso 是历史后缀：装载器仍然认（见 nbapp_lib.c），但新构建不再产出。
NSO     := $(OUT)/$(APP).nbe
DIR     := $(OUT)/$(APP).hpappdir

SRCS    ?= $(APP).c
MODULES ?=

# The SDK sources are compiled into the application image.  Keep the list short:
# everything here is code the author would otherwise have to write.
SDK_SRCS := $(SDK)/sdk/src/nbapp/nbapp.c \
            $(SDK)/sdk/src/nbapp/nbapp_arena.c \
            $(SDK)/sdk/src/nbapp/nbapp_lib.c \
            $(SDK)/sdk/src/nbapp/nbapp_libc.c \
            $(SDK)/sdk/src/nbapp/nbapp_fwfont.c \
            $(SDK)/sdk/src/hp_gfx.c \
            $(SDK)/sdk/src/hp_fonts.c \
            $(SDK)/sdk/src/hp_sys.c \
            $(SDK)/sdk/src/prime_hook.c \
            $(SDK)/sdk/platform/prime_input.S \
            $(SDK)/sdk/platform/hp_svc.s

# Extra include paths / defines go in EXTRA_CFLAGS, not CFLAGS: CFLAGS is set
# below with ?= so that a value inherited from the environment cannot silently
# replace the arch and freestanding flags the runtime depends on.
EXTRA_CFLAGS ?=
ARCH    := -mcpu=arm926ej-s -marm -mfloat-abi=soft
CFLAGS  ?= $(ARCH) -O2 -g -ffreestanding -fno-pic -fno-builtin \
           -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables \
           -MMD -MP -Wno-unused-parameter -DNB_LOG_ENABLE=$(LOG) -DNB_INPUT_HOOK=$(HOOK) -DNB_INPUT_PEND=$(PEND) -DNB_INPUT_KEYMASK=$(KEYMASK) -I$(SDK)/sdk/include -I$(SDK)/sdk/include/tcc -I$(SDK)/sdk/src -I$(SDK)/sdk/src/nbapp -I$(OUT)
CFLAGS  += $(EXTRA_CFLAGS)
LDFLAGS ?= -nostdlib -nostartfiles -Wl,--emit-relocs -Wl,--gc-sections \
           -Wl,-T,$(SDK)/sdk/platform/nbapp.ld
# libgcc must come AFTER the objects that need __aeabi_* helpers
LDLIBS  ?= -lgcc

.PHONY: all dir deploy clean check

all: dir

# 常驻中继 blob：nb_relay.c 编成位置无关 blob（无全局、无外调），再生成一个
# 头文件给 nbapp.c 用。$(OUT) 里的生成物，随 clean 一起删。
RELAY_HDR := $(OUT)/nb_relay_blob.h
$(RELAY_HDR): $(SDK)/sdk/src/nbapp/nb_relay.c $(SDK)/sdk/src/nbapp/nb_relay.h $(SDK)/tools/mkrelayblob.py | $(OUT)
	$(PYTHON) $(SDK)/tools/mkrelayblob.py $(ARMCC) $(OBJCOPY) $(NM) $(SDK)/sdk/src/nbapp/nb_relay.c $@

$(ELF): $(SRCS) $(SDK_SRCS) $(SDK)/sdk/platform/nbapp.ld $(RELAY_HDR) | $(OUT)
	$(ARMCC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRCS) $(SDK_SRCS) $(LDLIBS)
	@mkdir -p $(OUT)

$(NSO): $(ELF) $(SDK)/tools/mknso.py
	$(PYTHON) $(SDK)/tools/mknso.py $< $@ 1 0 1

# 应用目录默认**只放应用自己**：共享库从 C:\nblibs\ 装载，不随应用分发。
# 需要私有库（只给这个应用用）时 BUNDLE_MODULES=1，模块会一起拷进目录——
# 装载器先找应用目录，所以私有库优先于同名共享库。
BUNDLE_MODULES ?= 0

dir: $(NSO)
	@mkdir -p $(DIR)
	@rm -f $(DIR)/*.nso $(DIR)/*.nbl      # 清掉历史后缀与上一版残留
	@cp -f $(NSO) $(DIR)/$(APP).nbe
	@cp -f $(SDK)/templates/hpapp/app.hpapp    $(DIR)/$(APP).hpapp
	@cp -f $(SDK)/templates/hpapp/app.hpappprgm $(DIR)/$(APP).hpappprgm
	@cp -f $(SDK)/templates/hpapp/app.hpappnote $(DIR)/$(APP).hpappnote
	@cp -f $(if $(ICON),$(ICON),$(SDK)/templates/hpapp/icon.png) $(DIR)/icon.png
	@if [ -n "$(MODULES)" ]; then \
	    $(PYTHON) $(SDK)/tools/nbdeps.py $(OUT)/deps.txt $(MODULES) || exit 1; \
	fi
	@if [ "$(BUNDLE_MODULES)" = "1" ]; then \
	    for m in $(MODULES); do cp -f $$m $(DIR)/ || exit 1; done; \
	fi
	@$(PYTHON) $(SDK)/tools/gen_stub.py $(SDK)/templates/nbapp_main.py \
	     $(DIR)/main.py $(APP) $(APP).nbe $(ARENA)
	@echo "==> $(DIR)/"

# Copy into a mounted volume: make deploy CALC=/mnt/f/.../C/DATA
ifdef CALC
deploy: dir
	@cp -r $(DIR) $(CALC)/
	@echo "==> $(CALC)/$(APP).hpappdir/"
endif

check: $(ELF) $(NSO)
	@$(READELF) -h $< >/dev/null || { echo "check: READELF 不可用 ($(READELF))"; exit 1; }
	$(READELF) -h -S $< | head -20
	@$(PYTHON) -c "import sys; d=open('$(NSO)','rb').read(); \
import struct; h=struct.unpack('<IHHIIIIII', d[:32]); \
print('container: %d B code, %d reloc(s), entry 0x%x' % (h[4], h[6], h[5]))"

$(OUT):
	@mkdir -p $@

# Header dependencies: without these, editing nbapp.h silently keeps old objects
# and you spend an hour debugging a binary that was never rebuilt.
-include $(wildcard $(OUT)/*.d)

clean:
	rm -rf $(OUT)
