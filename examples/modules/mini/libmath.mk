# build the library object, then pack it
SDK    ?= ../../toolchain
ARMCC  := $(SDK)/armtc-tools/arm-none-eabi-gcc
OBJCOPY:= $(SDK)/armtc-tools/arm-none-eabi-objcopy

all: libmath.nbl

libmath.o: libmath.c
	$(ARMCC) -mcpu=arm926ej-s -marm -mfloat-abi=soft -O2 \
	         -ffreestanding -fno-pic -fno-builtin -fno-stack-protector \
	         -nostdlib -c -o $@ $<

libmath.elf: libmath.o lib.ld
	$(ARMCC) -mcpu=arm926ej-s -marm -mfloat-abi=soft -nostdlib \
	         -T lib.ld -o $@ libmath.o

libmath.nbl: libmath.elf ../../../tools/nblpack.py
	python3 ../../../tools/nblpack.py libmath.elf $@ --version 1 --abi-ledger ../../../abi

clean:
	rm -f libmath.o libmath.elf libmath.nbl
