# MyOS 🖥️

A complete custom x86 Operating System built from bare metal — bootloader to GUI.

---

## 📁 Project Structure

```
MyOS/
├── boot/                   ← Stage 1 & 2 bootloaders (NASM)
│   ├── boot.asm            Stage 1 MBR (512 bytes)
│   └── stage2.asm          Stage 2 (A20, VESA VBE, GDT, Protected Mode)
│
├── kernel/                 ← Kernel (C + x86 ASM)
│   ├── kernel.h / kernel.c Kernel main + VGA driver
│   ├── gdt/                Global Descriptor Table + TSS
│   ├── idt/                Interrupt Descriptor Table
│   ├── drivers/            PIC, Timer, Keyboard, Mouse, ATA, PCI, RTL8139
│   ├── memory/             PMM (bitmap), VMM (paging), Heap (kmalloc)
│   ├── proc/               Process manager + Round-Robin scheduler
│   ├── fs/                 VFS abstraction + FAT32 driver
│   ├── syscall/            INT 0x80 dispatcher + Ring 3 jump
│   ├── exec/               ELF32 loader + exec()
│   ├── net/                Ethernet + ARP + IPv4 + ICMP + UDP
│   └── gui/                Framebuffer + Font + Window Manager + Apps
│
├── userland/               ← User-space programs (Ring 3 ELF32)
│   ├── libc/               Minimal C library (syscall.h, stdio.h)
│   ├── crt0.c              C runtime (_start → main → exit)
│   ├── user.ld             Linker script (base 0x400000)
│   ├── hello/              Hello World ELF
│   ├── shell/              Interactive user-space shell
│   └── sysinfo/            System information program
│
├── linker.ld               Kernel linker script
└── Makefile                Full build system
```

---

## 🗺️ Phase Progress

| Phase | Feature | Files |
|-------|---------|-------|
| ✅ 1  | Boot Sector (Real Mode) | `boot/boot.asm` |
| ✅ 2  | Protected Mode + C Kernel | `boot/stage2.asm`, `kernel/kernel.c` |
| ✅ 3  | IDT, PIC, Timer, Keyboard | `kernel/idt/`, `kernel/drivers/` |
| ✅ 4  | PMM, VMM (Paging), Heap | `kernel/memory/` |
| ✅ 5  | Multitasking + Scheduler | `kernel/proc/` |
| ✅ 6  | ATA, VFS, FAT32 | `kernel/fs/`, `kernel/drivers/ata.c` |
| ✅ 7  | System Calls + Ring 3 | `kernel/syscall/`, `kernel/gdt/tss.c` |
| ✅ 8  | ELF Loader + exec() | `kernel/exec/` |
| ✅ 9  | PCI + RTL8139 + Network Stack | `kernel/drivers/pci.c`, `kernel/net/` |
| ✅ 10 | VESA VBE Framebuffer + GUI | `kernel/gui/framebuffer.c`, `kernel/gui/wm.c` |
| ✅ 11 | PS/2 Mouse + Window Drag + Calculator | `kernel/drivers/mouse.c`, `kernel/gui/gui.c` |
| ✅ 12 | Userland libc + Ring 3 Shell | `userland/libc/`, `userland/shell/` |

---

## ⚙️ Build & Run (WSL / Linux)

```bash
# Install tools (once)
sudo apt install nasm qemu-system-x86 build-essential

# Install cross-compiler (recommended)
# See: https://wiki.osdev.org/GCC_Cross-Compiler
# Or use: sudo apt install gcc-i686-linux-gnu (fallback)

# Build
make

# Run — Text mode (VGA 80x25)
make run

# Run — GUI mode (VESA 1024x768, PS/2 mouse)
make rungui

# Run — GUI + Network (RTL8139)
make runfs

# Debug with GDB
make debug
# Then: gdb -ex 'target remote :1234' -ex 'set arch i386'
```

---

## 🎮 Shell Commands (Kernel Shell)

```
help       - List all commands
clear      - Clear screen
info       - System info
mem        - Physical memory stats
heapdump   - Kernel heap blocks
malloctest - Test kmalloc/kfree
ps         - List processes
ticks      - Timer ticks since boot
ls [path]  - List directory (FAT32)
cat <file> - Print file contents
exec <elf> - Load & run ELF from disk  (e.g. exec /bin/shell)
calc       - Open GUI calculator window
ping <ip>  - Send ICMP ping
udpsend    - Send test UDP packet
pci        - List PCI devices
ifconfig   - Show network config
crash      - Test exception handler
```

---

## 🖥️ GUI Features (make rungui)

- **Desktop**: Dark gradient background with star field
- **Taskbar**: Bottom bar with OS label
- **Windows**: Draggable, closable, focusable (traffic-light buttons)
- **Terminal Window**: Scrolling text output
- **Calculator**: Clickable 4-function calculator
- **Mouse Cursor**: PS/2 arrow cursor
