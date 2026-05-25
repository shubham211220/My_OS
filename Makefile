# =============================================================
# MyOS — Makefile (Phase 10)
# Builds: kernel + GUI (VESA VBE framebuffer + Window Manager)
# =============================================================

BUILD   := build
BOOT    := boot
KERNEL  := kernel

# Try cross-compiler first, fall back to gcc with -m32
CC      := i686-elf-gcc
LD      := i686-elf-ld
ASM     := nasm

CFLAGS  := -m32 -ffreestanding -fno-stack-protector -fno-pic \
           -std=gnu11 -Wall -Wextra \
           -Wno-unused-function -Wno-address-of-packed-member \
           -Wno-unused-variable -Wno-unused-parameter \
           -O2 -I$(KERNEL)

LDFLAGS := -m elf_i386 -T linker.ld --oformat binary

# When using system GCC instead of cross-compiler, override LD to use gcc as linker
# This avoids -lgcc issues. Run: make CC=gcc LD=ld LDFLAGS_OVERRIDE=1
ifeq ($(CC),gcc)
    LD      := ld
    LDFLAGS := -m elf_i386 -T linker.ld --oformat binary
endif

# ── Output files ──────────────────────────────────────────────
BOOT_BIN    := $(BUILD)/boot.bin
STAGE2_BIN  := $(BUILD)/stage2.bin
DISK_IMAGE  := $(BUILD)/os.img

# ── C source files ────────────────────────────────────────────
C_SOURCES := \
    $(KERNEL)/kernel.c          \
    $(KERNEL)/gdt/gdt.c         \
    $(KERNEL)/gdt/tss.c         \
    $(KERNEL)/idt/idt.c         \
    $(KERNEL)/drivers/pic.c     \
    $(KERNEL)/drivers/timer.c   \
    $(KERNEL)/drivers/keyboard.c\
    $(KERNEL)/memory/pmm.c      \
    $(KERNEL)/memory/vmm.c      \
    $(KERNEL)/memory/heap.c     \
    $(KERNEL)/proc/process.c    \
    $(KERNEL)/proc/scheduler.c  \
    $(KERNEL)/drivers/ata.c     \
    $(KERNEL)/fs/vfs.c          \
    $(KERNEL)/fs/fat32.c        \
    $(KERNEL)/syscall/syscall.c \
    $(KERNEL)/syscall/user_init.c \
    $(KERNEL)/exec/elf.c         \
    $(KERNEL)/exec/exec.c         \
    $(KERNEL)/drivers/pci.c       \
    $(KERNEL)/drivers/rtl8139.c   \
    $(KERNEL)/net/net.c           \
    $(KERNEL)/gui/framebuffer.c   \
    $(KERNEL)/gui/font.c          \
    $(KERNEL)/gui/wm.c            \
    $(KERNEL)/gui/cursor.c        \
    $(KERNEL)/gui/gui.c           \
    $(KERNEL)/gui/app_calc.c      \
    $(KERNEL)/drivers/mouse.c

# ── ASM source files (ELF format — linked with kernel) ───────
ASM_SOURCES := \
    $(KERNEL)/kernel_entry.asm          \
    $(KERNEL)/gdt/gdt.asm               \
    $(KERNEL)/gdt/tss.asm               \
    $(KERNEL)/idt/idt.asm               \
    $(KERNEL)/proc/scheduler.asm        \
    $(KERNEL)/syscall/syscall_entry.asm \
    $(KERNEL)/syscall/usermode.asm

# ── Object files (in build/ mirroring source tree) ───────────
C_OBJECTS   := $(patsubst $(KERNEL)/%.c,   $(BUILD)/%.o, $(C_SOURCES))
ASM_OBJECTS := $(patsubst $(KERNEL)/%.asm, $(BUILD)/%.asm.o, $(ASM_SOURCES))
KERNEL_BIN  := $(BUILD)/kernel.bin

.PHONY: all run debug clean info check-tools

all: check-tools $(DISK_IMAGE)
	@echo ""
	@echo "  ╔══════════════════════════════════════════╗"
	@echo "  ║  MyOS Phase 11 — Build Complete!         ║"
	@echo "  ║  Mouse, Window Drag, GUI Calculator      ║"
	@echo "  ║  Run:  make rungui  (1024x768 + mouse)   ║"
	@echo "  ╚══════════════════════════════════════════╝"

# ── Tool check ────────────────────────────────────────────────
check-tools:
	@which nasm > /dev/null 2>&1 || { echo "ERROR: nasm not found. Run: sudo apt install nasm"; exit 1; }
	@which qemu-system-i386 > /dev/null 2>&1 || { echo "ERROR: qemu-system-i386 not found. Run: sudo apt install qemu-system-x86"; exit 1; }
	@if ! which $(CC) > /dev/null 2>&1; then \
	    echo "WARNING: $(CC) not found. Install i686-elf-gcc or run: make CC=gcc LD=ld"; \
	    exit 1; \
	fi

# ── Stage 1 bootloader ────────────────────────────────────────
$(BOOT_BIN): $(BOOT)/boot.asm
	@mkdir -p $(BUILD)
	$(ASM) -f bin $< -o $@

# ── Stage 2 bootloader ────────────────────────────────────────
$(STAGE2_BIN): $(BOOT)/stage2.asm
	@mkdir -p $(BUILD)
	$(ASM) -f bin $< -o $@

# ── Compile C files → object files ───────────────────────────
# The pattern rule handles all subdirectories under kernel/
$(BUILD)/%.o: $(KERNEL)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# ── Assemble kernel ASM files → ELF objects ──────────────────
$(BUILD)/%.asm.o: $(KERNEL)/%.asm
	@mkdir -p $(dir $@)
	$(ASM) -f elf32 $< -o $@

# ── Link kernel binary ────────────────────────────────────────
# kernel_entry must come first → handled by linker.ld
$(KERNEL_BIN): $(ASM_OBJECTS) $(C_OBJECTS)
	$(LD) $(LDFLAGS) $^ -o $@
	@printf "Kernel: %d bytes\n" $$(wc -c < $@)

# ── Assemble disk image ───────────────────────────────────────
$(DISK_IMAGE): $(BOOT_BIN) $(STAGE2_BIN) $(KERNEL_BIN)
	dd if=/dev/zero      of=$@ bs=512 count=8192 2>/dev/null
	dd if=$(BOOT_BIN)    of=$@ bs=512 seek=0  conv=notrunc 2>/dev/null
	dd if=$(STAGE2_BIN)  of=$@ bs=512 seek=1  conv=notrunc 2>/dev/null
	dd if=$(KERNEL_BIN)  of=$@ bs=512 seek=5  conv=notrunc 2>/dev/null
	@KERN_SECTORS=$$(( ($$(wc -c < $(KERNEL_BIN)) + 511) / 512 )); \
	 echo "Disk image: $(DISK_IMAGE)  (kernel = $$KERN_SECTORS sectors, load needs $$KERN_SECTORS <= 159)"

# ── Run ───────────────────────────────────────────────────────
# ── Run (no network) ─────────────────────────────────────────────
run: all
	qemu-system-i386 -drive format=raw,file=$(DISK_IMAGE) \
	    -m 32M -no-reboot -no-shutdown -vga std

# ── Run with GUI + Mouse (VESA VBE 1024x768) ─────────────────
# -vga std    : enables VBE BIOS (required for VESA modes)
# -usb        : USB bus (needed for tablet mouse in some configs)
# -device usb-tablet : absolute mouse positioning (no capture needed)
rungui: all
	qemu-system-i386 -drive format=raw,file=$(DISK_IMAGE) \
	    -m 64M -no-reboot -no-shutdown \
	    -vga std \
	    -usb -device usb-tablet

# ── Run with network (RTL8139) ───────────────────────────────
runnw: all
	qemu-system-i386 -drive format=raw,file=$(DISK_IMAGE) \
	    -m 32M -no-reboot -no-shutdown -vga std \
	    -netdev user,id=net0 \
	    -device rtl8139,netdev=net0

# ── Run with network + FAT32 ─────────────────────────────────
# ── Run with network + FAT32 ─────────────────────────────────
runfs: all fat
	qemu-system-i386 \
	    -drive format=raw,file=$(DISK_IMAGE) \
	    -drive format=raw,file=$(BUILD)/fat32.img \
	    -m 32M -no-reboot -no-shutdown -vga std \
	    -netdev user,id=net0 \
	    -device rtl8139,netdev=net0

# ── Create a FAT32 test disk image ───────────────────────────
# Requires mkfs.fat (mtools package: sudo apt install mtools)
FAT_IMG := $(BUILD)/fat32.img

fat: $(FAT_IMG)

$(FAT_IMG): userland
	@mkdir -p $(BUILD)
	dd if=/dev/zero of=$@ bs=1M count=32 2>/dev/null
	mkfs.fat -F 32 -n "MYOSDISK" $@
	# Copy text test files
	echo 'Hello from MyOS File System!' > /tmp/myos_hello.txt
	echo 'This is a test file on FAT32.' > /tmp/myos_test.txt
	mcopy -i $@ /tmp/myos_hello.txt ::hello.txt
	mcopy -i $@ /tmp/myos_test.txt  ::test.txt
	# Create /bin and copy all ELF binaries
	mmd -i $@ ::bin
	mcopy -i $@ $(BUILD)/userland/hello   ::bin/hello
	mcopy -i $@ $(BUILD)/userland/shell   ::bin/shell
	mcopy -i $@ $(BUILD)/userland/sysinfo ::bin/sysinfo
	# Create /docs
	mmd -i $@ ::docs
	echo 'MyOS v0.12 - Phase 12 Documentation' > /tmp/myos_readme.txt
	mcopy -i $@ /tmp/myos_readme.txt ::docs/readme.txt
	@echo "FAT32 disk: /bin/hello /bin/shell /bin/sysinfo /docs/readme.txt"

# ── Build userland ELF programs ───────────────────────────────
# Uses i686-elf-gcc to produce bare-metal ELF32 executables.
# All programs are linked with crt0.c and user.ld (base 0x400000).

USER_CC     := i686-elf-gcc
USER_CFLAGS := -m32 -ffreestanding -fno-stack-protector -fno-pic \
               -nostdlib -nostartfiles -nodefaultlibs -static \
               -Wall -O2 -Iuserland
USER_LD     := userland/user.ld

.PHONY: userland
userland: $(BUILD)/userland/hello \
          $(BUILD)/userland/shell \
          $(BUILD)/userland/sysinfo
	@echo "  Userland binaries built."

# hello
$(BUILD)/userland/hello: userland/hello/hello.c userland/crt0.c $(USER_LD)
	@mkdir -p $(BUILD)/userland
	$(USER_CC) $(USER_CFLAGS) -T $(USER_LD) \
	    userland/crt0.c userland/hello/hello.c \
	    -o $@
	@echo "  Built: $@ ($$(wc -c < $@) bytes)"

# shell
$(BUILD)/userland/shell: userland/shell/shell.c userland/crt0.c $(USER_LD)
	@mkdir -p $(BUILD)/userland
	$(USER_CC) $(USER_CFLAGS) -T $(USER_LD) \
	    userland/crt0.c userland/shell/shell.c \
	    -o $@
	@echo "  Built: $@ ($$(wc -c < $@) bytes)"

# sysinfo
$(BUILD)/userland/sysinfo: userland/sysinfo/sysinfo.c userland/crt0.c $(USER_LD)
	@mkdir -p $(BUILD)/userland
	$(USER_CC) $(USER_CFLAGS) -T $(USER_LD) \
	    userland/crt0.c userland/sysinfo/sysinfo.c \
	    -o $@
	@echo "  Built: $@ ($$(wc -c < $@) bytes)"

# ── Debug with GDB ────────────────────────────────────────────
debug: all
	@echo "Connect: gdb -ex 'target remote :1234' -ex 'set arch i386'"
	qemu-system-i386 -drive format=raw,file=$(DISK_IMAGE) \
	    -m 32M -no-reboot -no-shutdown -s -S

# ── Size report ───────────────────────────────────────────────
info: $(DISK_IMAGE)
	@echo "=== Binary Sizes ==="
	@printf "  Stage 1:  %6d bytes\n" $$(wc -c < $(BOOT_BIN))
	@printf "  Stage 2:  %6d bytes\n" $$(wc -c < $(STAGE2_BIN))
	@printf "  Kernel:   %6d bytes\n" $$(wc -c < $(KERNEL_BIN))

clean:
	rm -rf $(BUILD)
	@echo "Cleaned."
