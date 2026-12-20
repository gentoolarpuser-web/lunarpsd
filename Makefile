CC      := gcc
LD      := ld
OBJCOPY := objcopy

CFLAGS  := -std=gnu11 -ffreestanding -nostdlib -fno-builtin \
           -fno-stack-protector -fno-pie -m64 -mcmodel=kernel \
           -mno-red-zone -Wall -Wextra -Isrc

KERNEL  := build/vezer.kernel
ISO     := vezer.iso
ISO_STAGING := build/iso

CFILES  := $(shell find src -name '*.c' | sort)
HEADERS := $(shell find src -name '*.h' | sort)
AFILES  := $(shell find src -name '*.asm' | sort)
COBJS   := $(patsubst src/%.c,build/%.o,$(CFILES))
AOBJS   := $(patsubst src/%.asm,build/%.ao,$(AFILES))
OBJS    := $(AOBJS) $(COBJS)

QEMU_FLAGS := -cdrom $(ISO) -serial stdio -no-reboot -no-shutdown \
              -d int,cpu_reset -D build/qemu.log

.PHONY: all iso run clean

all: $(KERNEL)

$(KERNEL): $(OBJS) linker.ld
	@mkdir -p build
	$(LD) -nostdlib -T linker.ld -o $@ $(OBJS)

build/%.o: src/%.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/%.ao: src/%.asm
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -x assembler -c $< -o $@

iso: $(KERNEL) grub/grub.cfg
	@mkdir -p $(ISO_STAGING)/boot/grub
	cp $(KERNEL) $(ISO_STAGING)/boot/vezer.kernel
	cp grub/grub.cfg $(ISO_STAGING)/boot/grub/grub.cfg
	grub-mkrescue -o $(ISO) $(ISO_STAGING)

run: iso
	qemu-system-x86_64 $(QEMU_FLAGS)

clean:
	rm -rf build $(ISO)
