CC      := gcc
LD      := ld
OBJCOPY := objcopy

CFLAGS  := -std=gnu11 -ffreestanding -nostdlib -fno-builtin \
           -fno-stack-protector -fno-pie -m64 -mcmodel=kernel \
           -mno-red-zone -Wall -Wextra -Isrc -Isrc/linuxkpi/include

KERNEL  := build/vezer.kernel
ISO     := vezer.iso
ISO_STAGING := build/iso
INITRD  := initrd.tar
LUNAR_ISO := lunarpsd.iso
ROOTFS_FILES := $(shell find rootfs -type f 2>/dev/null | sort)

# Linux x86_64 userland binaries (no libc), packed into /bin of the
# initrd. Size matters: every lpkg package carries a copy of lunarbox.
USERLAND_CFLAGS := -Os -ffreestanding -static -nostdlib -no-pie \
                  -fno-stack-protector -fno-builtin \
                  -fno-asynchronous-unwind-tables -ffunction-sections \
                  -fdata-sections -Wl,--gc-sections -Wl,--build-id=none -s
USERLAND_SRCS := $(wildcard userland/*.c)
USERLAND_BINS := $(patsubst userland/%.c,rootfs/bin/%,$(USERLAND_SRCS))
REPO_DB := rootfs/var/repo/REPO.DB

CFILES  := $(shell find src -name '*.c' | sort)
HEADERS := $(shell find src -name '*.h' | sort)
AFILES  := $(shell find src -name '*.asm' | sort)
COBJS   := $(patsubst src/%.c,build/%.o,$(CFILES))
AOBJS   := $(patsubst src/%.asm,build/%.ao,$(AFILES))
OBJS    := $(AOBJS) $(COBJS)

QEMU_FLAGS := -m 512M -cdrom $(ISO) -serial stdio -no-reboot -no-shutdown \
              -d int,cpu_reset -D build/qemu.log

.PHONY: all iso run clean initrd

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

initrd: $(INITRD)

rootfs/bin/%: userland/%.c
	@mkdir -p rootfs/bin
	$(CC) $(USERLAND_CFLAGS) -o $@ $<

# The lpkg repository: sorted fixed-record REPO.DB (100,000+ packages)
# plus the shared /lib/lunarbox.elf, generated from the built binary.
$(REPO_DB): rootfs/bin/lunarbox scripts/gen_repo.py
	python3 scripts/gen_repo.py rootfs/bin/lunarbox

$(INITRD): $(ROOTFS_FILES) $(USERLAND_BINS) $(REPO_DB)
	tar --sort=name --owner=0 --group=0 --numeric-owner \
	    --mtime='@1735689600' -cf $@ -C rootfs .

iso: $(KERNEL) $(INITRD) grub/grub.cfg
	@mkdir -p $(ISO_STAGING)/boot/grub
	cp $(KERNEL) $(ISO_STAGING)/boot/vezer.kernel
	cp $(INITRD) $(ISO_STAGING)/boot/initrd.tar
	cp grub/grub.cfg $(ISO_STAGING)/boot/grub/grub.cfg
	grub-mkrescue -o $(ISO) $(ISO_STAGING)
	ln -sf $(ISO) $(LUNAR_ISO)

run: iso
	qemu-system-x86_64 $(QEMU_FLAGS)

clean:
	rm -rf build $(ISO) $(INITRD) $(LUNAR_ISO) rootfs/bin \
	       rootfs/var/repo/REPO.DB rootfs/lib/lunarbox.elf
