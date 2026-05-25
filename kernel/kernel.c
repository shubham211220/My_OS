/*
 * MyOS — Kernel Main (Phase 10)
 * File: kernel/kernel.c
 *
 * Now with: GDT, IDT, PIC, Timer, Keyboard, PMM, VMM, Heap,
 *           Scheduler, FAT32, Syscalls, ELF, Network, GUI!
 */

#include "kernel.h"
#include "gdt/gdt.h"
#include "idt/idt.h"
#include "drivers/pic.h"
#include "drivers/timer.h"
#include "drivers/keyboard.h"
#include "memory/pmm.h"
#include "memory/vmm.h"
#include "memory/heap.h"
#include "proc/process.h"
#include "proc/scheduler.h"
#include "drivers/ata.h"
#include "fs/vfs.h"
#include "fs/fat32.h"
#include "gdt/tss.h"
#include "syscall/syscall.h"
#include "syscall/usermode.h"
#include "syscall/user_init.h"
#include "exec/exec.h"
#include "drivers/pci.h"
#include "drivers/rtl8139.h"
#include "net/net.h"
#include "gui/framebuffer.h"
#include "gui/font.h"
#include "gui/wm.h"
#include "gui/cursor.h"
#include "gui/gui.h"
#include "gui/app_calc.h"
#include "drivers/mouse.h"

/* ── VGA Driver ─────────────────────────────────────────────── */
#define VGA_ADDRESS  0xB8000
#define VGA_COLS     80
#define VGA_ROWS     25

volatile uint16_t* vga_buffer = (volatile uint16_t*) VGA_ADDRESS;
static int cursor_row = 0;
static int cursor_col = 0;
static uint8_t current_color = VGA_WHITE;

void vga_set_color(uint8_t color) { current_color = color; }

void vga_clear(void) {
    for (int i = 0; i < VGA_ROWS * VGA_COLS; i++)
        vga_buffer[i] = (uint16_t)(0x0F << 8 | ' ');
    cursor_row = cursor_col = 0;
}

static void vga_scroll(void) {
    for (int r = 0; r < VGA_ROWS - 1; r++)
        for (int c = 0; c < VGA_COLS; c++)
            vga_buffer[r * VGA_COLS + c] = vga_buffer[(r+1) * VGA_COLS + c];
    for (int c = 0; c < VGA_COLS; c++)
        vga_buffer[(VGA_ROWS-1) * VGA_COLS + c] = (uint16_t)(0x0F << 8 | ' ');
    cursor_row = VGA_ROWS - 1;
}

void vga_putchar(char c) {
    if      (c == '\n') { cursor_col = 0; cursor_row++; }
    else if (c == '\r') { cursor_col = 0; }
    else if (c == '\b') { if (cursor_col > 0) { cursor_col--; vga_buffer[cursor_row * VGA_COLS + cursor_col] = (uint16_t)(current_color << 8 | ' '); } }
    else {
        vga_buffer[cursor_row * VGA_COLS + cursor_col] = (uint16_t)(current_color << 8 | (uint8_t)c);
        cursor_col++;
    }
    if (cursor_col >= VGA_COLS) { cursor_col = 0; cursor_row++; }
    if (cursor_row >= VGA_ROWS) { vga_scroll(); }
}

void vga_puts(const char* s) { while (*s) vga_putchar(*s++); }

void vga_puts_color(const char* s, uint8_t color) {
    uint8_t old = current_color; current_color = color;
    vga_puts(s);
    current_color = old;
}

void vga_put_hex(uint32_t v) {
    char h[] = "0123456789ABCDEF";
    vga_puts("0x");
    for (int i = 7; i >= 0; i--) vga_putchar(h[(v >> (i*4)) & 0xF]);
}

void vga_put_int(int v) {
    if (v < 0) { vga_putchar('-'); v = -v; }
    if (v == 0) { vga_putchar('0'); return; }
    char buf[12]; int i = 0;
    while (v > 0) { buf[i++] = '0' + v % 10; v /= 10; }
    for (int j = i-1; j >= 0; j--) vga_putchar(buf[j]);
}

/* ── Simple string helpers ──────────────────────────────────── */
static int str_len(const char* s) { int n=0; while(s[n]) n++; return n; }
static int str_cmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return *a - *b;
}
static void str_copy(char* dst, const char* src) {
    while (*src) *dst++ = *src++;
    *dst = 0;
}

/* ── Mini Shell ─────────────────────────────────────────────── */
#define CMD_MAX 128

static char cmd_buf[CMD_MAX];
static int  cmd_len = 0;

/* Forward declaration — shell_task is defined after shell_handle_key */
static void shell_task(void);

static void shell_print_prompt(void) {
    vga_puts_color("\nMyOS", VGA_LGREEN);
    vga_puts_color("> ", VGA_WHITE);
}

static void shell_run_command(void) {
    if (cmd_len == 0) return;

    if (str_cmp(cmd_buf, "help") == 0) {
        vga_puts_color("\nAvailable commands:\n", VGA_YELLOW);
        vga_puts("  help       - Show this help\n");
        vga_puts("  clear      - Clear the screen\n");
        vga_puts("  info       - System information\n");
        vga_puts("  ticks      - Show timer tick count\n");
        vga_puts("  mem        - Physical memory usage\n");
        vga_puts("  heapdump   - Show heap block list\n");
        vga_puts("  malloctest - Test kmalloc/kfree\n");
        vga_puts("  ps         - List all processes\n");
        vga_puts("  calc      - Open GUI calculator\n");
        vga_puts("  ls [path]  - List directory\n");
        vga_puts("  cat <file> - Print file contents\n");
        vga_puts("  stat <f>   - File information\n");
        vga_puts("  usermode   - Launch first Ring-3 user program\n");
        vga_puts("  exec <file>- Load & run ELF binary from disk\n");
        vga_puts("  ping <ip>  - Send ICMP ping\n");
        vga_puts("  udpsend    - Send a test UDP packet\n");
        vga_puts("  pci        - List PCI devices\n");
        vga_puts("  ifconfig   - Show network config\n");
        vga_puts("  echo <msg> - Echo a message\n");
        vga_puts("  crash      - Test exception handler (div by 0)\n");

    } else if (str_cmp(cmd_buf, "clear") == 0) {
        vga_clear();

    } else if (str_cmp(cmd_buf, "info") == 0) {
        vga_puts_color("\n  System Info:\n", VGA_CYAN);
        vga_puts("  OS:       MyOS v0.3\n");
        vga_puts("  Mode:     32-bit Protected Mode + Paging\n");
        vga_puts("  GDT:      5 entries (null/kcode/kdata/ucode/udata)\n");
        vga_puts("  IDT:      256 gates (21 exceptions + 16 IRQs)\n");
        vga_puts("  PIC:      IRQs remapped to INT 32-47\n");
        vga_puts("  Timer:    1000 Hz\n");
        vga_puts("  Keyboard: PS/2 (US QWERTY)\n");
        vga_puts("  VGA:      80x25 text mode @ 0xB8000\n");
        vga_puts("  PMM:      Bitmap allocator (4KB pages)\n");
        vga_puts("  VMM:      Identity-mapped, paging ON\n");
        vga_puts("  Heap:     kmalloc/kfree active\n");

    } else if (str_cmp(cmd_buf, "ticks") == 0) {
        vga_puts("\n  Ticks since boot: ");
        vga_put_int(timer_get_ticks());
        vga_puts(" ms\n");

    } else if (str_cmp(cmd_buf, "mem") == 0) {
        uint32_t free_p  = pmm_get_free_pages();
        uint32_t total_p = pmm_get_total_pages();
        uint32_t used_p  = total_p - free_p;
        vga_puts_color("\n  Physical Memory:\n", VGA_CYAN);
        vga_puts("  Total pages : "); vga_put_int(total_p);
        vga_puts(" ("); vga_put_int(total_p * 4); vga_puts(" KB)\n");
        vga_puts("  Used  pages : "); vga_put_int(used_p);
        vga_puts(" ("); vga_put_int(used_p * 4); vga_puts(" KB)\n");
        vga_puts("  Free  pages : "); vga_put_int(free_p);
        vga_puts(" ("); vga_put_int(free_p * 4); vga_puts(" KB)\n");

    } else if (str_cmp(cmd_buf, "heapdump") == 0) {
        heap_dump();

    } else if (str_cmp(cmd_buf, "malloctest") == 0) {
        vga_puts_color("\n  Testing kmalloc/kfree...\n", VGA_YELLOW);
        void* a = kmalloc(64);   vga_puts("  kmalloc(64)  = "); vga_put_hex((uint32_t)a); vga_putchar('\n');
        void* b = kmalloc(128);  vga_puts("  kmalloc(128) = "); vga_put_hex((uint32_t)b); vga_putchar('\n');
        void* c = kmalloc(256);  vga_puts("  kmalloc(256) = "); vga_put_hex((uint32_t)c); vga_putchar('\n');
        kfree(b);
        vga_puts("  kfree(b) done\n");
        void* d = kmalloc(64);   vga_puts("  kmalloc(64)  = "); vga_put_hex((uint32_t)d); vga_puts(" (reused b?)\n");
        kfree(a); kfree(c); kfree(d);
        vga_puts_color("  All freed. Heap should be clean.\n", VGA_LGREEN);

    } else if (cmd_buf[0]=='e' && cmd_buf[1]=='c' && cmd_buf[2]=='h' && cmd_buf[3]=='o' && cmd_buf[4]==' ') {
        vga_putchar('\n');
        vga_puts(cmd_buf + 5);
        vga_putchar('\n');

    } else if (str_cmp(cmd_buf, "ps") == 0) {
        process_print_list();

    } else if (str_cmp(cmd_buf, "ls") == 0 ||
               (cmd_buf[0]=='l' && cmd_buf[1]=='s' && cmd_buf[2]==' ')) {
        const char* path = (cmd_buf[2] == ' ') ? cmd_buf + 3 : "/";
        vga_puts_color("\n  Directory: ", VGA_YELLOW);
        vga_puts(path);
        vga_puts("\n  ────────────────────────────────────────────\n");
        uint32_t idx = 0;
        vfs_node_t* entry;
        while ((entry = vfs_readdir(path, idx++)) != NULL) {
            if (entry->flags & VFS_DIRECTORY) {
                vga_puts_color("  [DIR]  ", VGA_LCYAN);
            } else {
                vga_puts_color("  [FILE] ", VGA_LGREEN);
            }
            vga_puts(entry->name);
            if (!(entry->flags & VFS_DIRECTORY)) {
                vga_puts(" (");
                vga_put_int(entry->size);
                vga_puts(" bytes)");
            }
            vga_putchar('\n');
        }
        if (idx == 1) vga_puts("  (empty directory)\n");

    } else if (cmd_buf[0]=='c' && cmd_buf[1]=='a' &&
               cmd_buf[2]=='t' && cmd_buf[3]==' ') {
        char filepath[128];
        str_copy(filepath, cmd_buf + 4);
        int fd = vfs_open(filepath, O_READ);
        if (fd < 0) {
            vga_puts_color("  cat: file not found: ", VGA_LRED);
            vga_puts(filepath);
            vga_putchar('\n');
        } else {
            vga_putchar('\n');
            char buf[512];
            int32_t n;
            while ((n = vfs_read(fd, buf, sizeof(buf) - 1)) > 0) {
                buf[n] = '\0';
                vga_puts(buf);
            }
            vga_putchar('\n');
            vfs_close(fd);
        }

    } else if (str_cmp(cmd_buf, "stat") == 0 ||
               (cmd_buf[0]=='s' && cmd_buf[1]=='t' &&
                cmd_buf[2]=='a' && cmd_buf[3]=='t' && cmd_buf[4]==' ')) {
        vfs_stat_t st;
        if (vfs_stat(cmd_buf + 5, &st)) {
            vga_puts_color("\n  File: ", VGA_CYAN); vga_puts(st.name); vga_putchar('\n');
            vga_puts("  Size:  "); vga_put_int(st.size); vga_puts(" bytes\n");
            vga_puts("  Type:  ");
            vga_puts((st.flags & VFS_DIRECTORY) ? "Directory\n" : "Regular file\n");
            vga_puts("  Inode: "); vga_put_int(st.inode); vga_putchar('\n');
        } else {
            vga_puts_color("  stat: not found\n", VGA_LRED);
        }

    } else if (str_cmp(cmd_buf, "usermode") == 0) {
        vga_puts_color("\n  Launching user_init() in Ring 3...\n", VGA_YELLOW);
        /*
         * Allocate a user stack: 16KB, placed at a known address.
         * In Ring 3, the CPU uses this stack (not the kernel stack).
         * We allocate it from the heap for now.
         */
        #define USER_STACK_SIZE  16384
        uint8_t* user_stack_base = (uint8_t*)kmalloc(USER_STACK_SIZE);
        if (!user_stack_base) {
            vga_puts_color("  No memory for user stack!\n", VGA_LRED);
        } else {
            /* Stack pointer = top of the allocated region (stack grows DOWN) */
            uint32_t user_stack_top = (uint32_t)(user_stack_base + USER_STACK_SIZE);
            /* Update TSS with current process's kernel stack */
            tss_set_kernel_stack(process_get_current()->kernel_stack);
            /* JUMP — this switches to Ring 3, user_init() runs, calls SYS_EXIT */
            jump_to_usermode((uint32_t)user_init, user_stack_top);
            /* We return here after user_init() calls SYS_EXIT (process_exit) */
            /* Actually, process_exit() calls scheduler_yield() and never returns here */
        }

    } else if (cmd_buf[0]=='e' && cmd_buf[1]=='x' &&
               cmd_buf[2]=='e' && cmd_buf[3]=='c' && cmd_buf[4]==' ') {
        const char* elf_path = cmd_buf + 5;
        vga_puts_color("\n  Loading ELF: ", VGA_YELLOW);
        vga_puts(elf_path);
        vga_putchar('\n');
        /*
         * do_exec() will:
         *   1. Open the file from VFS
         *   2. Parse ELF headers
         *   3. Create new page directory
         *   4. Load segments into memory
         *   5. Jump to Ring 3 at the entry point
         * If the file isn't found or isn't valid ELF, it prints an error.
         */
        if (!do_exec(elf_path)) {
            vga_puts_color("  exec failed.\n", VGA_LRED);
        }
        /* If do_exec succeeds, we never reach here */

    } else if (str_cmp(cmd_buf, "pci") == 0) {
        pci_scan_all();

    } else if (str_cmp(cmd_buf, "ifconfig") == 0) {
        char ip_str[20];
        net_ip_to_str(net_get_ip(), ip_str);
        vga_puts_color("\n  eth0:\n", VGA_CYAN);
        vga_puts("    inet "); vga_puts(ip_str); vga_puts("  mask 255.255.255.0\n");
        const uint8_t* m = rtl8139_get_mac();
        vga_puts("    ether ");
        static const char hex[] = "0123456789abcdef";
        for (int i = 0; i < 6; i++) {
            vga_putchar(hex[m[i]>>4]); vga_putchar(hex[m[i]&0xF]);
            if (i < 5) vga_putchar(':');
        }
        vga_putchar('\n');

    } else if (cmd_buf[0]=='p' && cmd_buf[1]=='i' &&
               cmd_buf[2]=='n' && cmd_buf[3]=='g' && cmd_buf[4]==' ') {
        uint32_t dst = net_ip_from_str(cmd_buf + 5);
        if (dst == 0) {
            vga_puts_color("  ping: invalid IP\n", VGA_LRED);
        } else {
            vga_puts("  PING "); vga_puts(cmd_buf + 5); vga_puts("...\n");
            /*
             * We can't just SEND a ping here — we need the target's MAC first.
             * arp_request() broadcasts "who has <dst_ip>?"
             * When the reply comes in (via IRQ), the ARP cache is populated.
             * Next ping will find the MAC and actually send the ICMP packet.
             * This is exactly how Linux ping works on first packet.
             */
            arp_request(dst);
            vga_puts("  ARP request sent. Wait 1s and ping again to send ICMP.\n");
        }

    } else if (str_cmp(cmd_buf, "udpsend") == 0) {
        /* Send a test UDP packet to 10.0.2.2:9999 (QEMU host) */
        const char* msg = "Hello from MyOS UDP!";
        int msg_len = 0; while (msg[msg_len]) msg_len++;
        uint32_t host = net_ip_from_str("10.0.2.2");
        vga_puts("  Sending UDP to 10.0.2.2:9999...\n");
        udp_send(host, 1234, 9999, msg, (uint16_t)msg_len);
        vga_puts("  (Check with: nc -lu 9999 on host)\n");

    } else if (str_cmp(cmd_buf, "calc") == 0) {
        if (fb_available()) {
            app_calc_open();
            vga_puts_color("  Calculator opened.\n", VGA_LGREEN);
        } else {
            vga_puts_color("  GUI not available (no VBE).\n", VGA_YELLOW);
        }

    } else if (str_cmp(cmd_buf, "crash") == 0) {

        vga_puts_color("\n  Triggering divide by zero...\n", VGA_LRED);
        /* This will fire INT 0 — our exception handler catches it */
        int x = 0;
        int y = 1 / x;   /* Divide by zero — triggers #DE exception */
        (void)y;

    } else {
        vga_puts_color("\n  Unknown command: ", VGA_LRED);
        vga_puts(cmd_buf);
        vga_puts("\n  Type 'help' for available commands.\n");
    }
}

static void shell_handle_key(char c) {
    if (c == '\n') {
        /* Enter key — execute command */
        cmd_buf[cmd_len] = '\0';
        shell_run_command();
        cmd_len = 0;
        shell_print_prompt();

    } else if (c == '\b') {
        /* Backspace — remove last character */
        if (cmd_len > 0) {
            cmd_len--;
            vga_putchar('\b');
        }

    } else if (cmd_len < CMD_MAX - 1) {
        /* Normal character */
        cmd_buf[cmd_len++] = c;
        vga_putchar(c);
    }
}

/* ── shell_task: The shell runs as its own process ──────────── */
/*
 * This function is the entry point for the shell process.
 * It runs as a kernel task, scheduled alongside any other tasks.
 * The idle task (kernel_main's loop) just yields continuously.
 */
static void shell_task(void) {
    shell_print_prompt();

    while (1) {
        if (keyboard_haschar()) {
            char c = keyboard_getchar();
            shell_handle_key(c);
        }
        scheduler_yield();  /* Let other processes run while waiting */
    }
}

/* ══════════════════════════════════════════════════════════════
 * KERNEL MAIN
 * ══════════════════════════════════════════════════════════════ */
void kernel_main(void) {
    vga_clear();

    /* ── Banner ────────────────────────────────────────────── */
    for (int i = 0; i < VGA_COLS; i++)
        vga_buffer[i] = (uint16_t)(0x1F << 8 | ' ');   /* Blue header bar */

    cursor_row = 0; cursor_col = 20;
    vga_puts_color("  M Y O S   v 0 . 1 0  -  K E R N E L  G U I  ", 0x1F);
    cursor_row = 1; cursor_col = 0;

    /* ── Phase 10: Try to init GUI framebuffer ─────────────── */
    if (fb_init()) {
        wm_init();
        /* GUI available — messages will go to both VGA text and GUI */
        vga_puts_color("  [GUI] ", VGA_LGREEN);
        vga_puts("Framebuffer active! Resolution: ");
        vga_put_int((int)fb_get_width());
        vga_puts("x");
        vga_put_int((int)fb_get_height());
        vga_puts(" pixels\n");
    } else {
        vga_puts_color("  [GUI] ", VGA_YELLOW);
        vga_puts("No VESA VBE — running in text mode\n");
    }

    /* ── Init sequence ─────────────────────────────────────── */
    vga_puts_color("\n  [BOOT] ", VGA_LGREEN);
    vga_puts("Initializing kernel subsystems...\n");

    /* 1. GDT */
    vga_puts_color("  [ 1 ] ", VGA_CYAN); vga_puts("GDT... ");
    gdt_init();
    vga_puts_color("OK\n", VGA_LGREEN);

    /* 2. PIC — must come BEFORE IDT/STI */
    vga_puts_color("  [ 2 ] ", VGA_CYAN); vga_puts("PIC (IRQ remapping)... ");
    pic_init();
    vga_puts_color("OK  (IRQs mapped to INT 32-47)\n", VGA_LGREEN);

    /* 3. IDT — enables interrupts at end (STI) */
    vga_puts_color("  [ 3 ] ", VGA_CYAN); vga_puts("IDT (256 gates)... ");
    idt_init();
    vga_puts_color("OK  (interrupts enabled)\n", VGA_LGREEN);

    /* 4. Timer (1000 Hz = 1ms per tick) */
    vga_puts_color("  [ 4 ] ", VGA_CYAN); vga_puts("PIT Timer @ 1000 Hz... ");
    timer_init(1000);
    vga_puts_color("OK\n", VGA_LGREEN);

    /* 5. Keyboard */
    vga_puts_color("  [ 5 ] ", VGA_CYAN); vga_puts("PS/2 Keyboard... ");
    keyboard_init();
    vga_puts_color("OK\n", VGA_LGREEN);

    /* 6. Physical Memory Manager */
    vga_puts_color("  [ 6 ] ", VGA_CYAN); vga_puts("Physical Memory Manager...\n");
    /* Available RAM: from 0x200000 (2MB) to 0x2000000 (32MB) */
    /* Below 2MB is reserved for kernel code, stack, VGA, etc. */
    pmm_init(0x200000, 0x2000000);

    /* 7. Virtual Memory / Paging */
    vga_puts_color("  [ 7 ] ", VGA_CYAN); vga_puts("Paging (VMM)... ");
    vmm_init();
    vga_puts_color("OK\n", VGA_LGREEN);

    /* 8. Kernel Heap */
    vga_puts_color("  [ 8 ] ", VGA_CYAN); vga_puts("Kernel Heap (kmalloc)... ");
    heap_init();
    vga_puts_color("OK\n", VGA_LGREEN);

    /* 9. TSS — must come after GDT, before user mode */
    vga_puts_color("  [ 9 ] ", VGA_CYAN); vga_puts("TSS (Task State Segment)... ");
    tss_init(0x90000);

    /* 10. Syscall dispatcher (INT 0x80, DPL=3) */
    vga_puts_color("  [10 ] ", VGA_CYAN); vga_puts("Syscall INT 0x80... ");
    syscall_init();

    /* 11. Process Manager & Scheduler */
    vga_puts_color("  [11 ] ", VGA_CYAN); vga_puts("Process Manager...\n");
    process_init();
    process_create("shell", shell_task, 5);
    scheduler_start();

    /* 12. ATA Disk Driver */
    vga_puts_color("  [12 ] ", VGA_CYAN); vga_puts("ATA Disk Driver...\n");
    bool ata_ok = ata_init();

    /* 13. VFS */
    vga_puts_color("  [13 ] ", VGA_CYAN); vga_puts("Virtual File System... ");
    vfs_init();
    vga_puts_color("OK\n", VGA_LGREEN);

    /* 14. FAT32 */
    if (ata_ok) {
        vga_puts_color("  [14 ] ", VGA_CYAN); vga_puts("FAT32 Filesystem...\n");
        vfs_node_t* fat_root = fat32_init(2048);
        if (fat_root) {
            vfs_mount("/", fat_root);
        } else {
            vga_puts_color("  [FS]  ", VGA_YELLOW);
            vga_puts("No FAT32 found. Run 'make fat' then 'make runfs'.\n");
        }
    }


    /* 15. Network Stack */
    vga_puts_color("  [15 ] ", VGA_CYAN); vga_puts("Network Stack...\n");
    /*
     * QEMU user-mode networking assigns:
     *   Guest IP:   10.0.2.15
     *   Gateway:    10.0.2.2
     *   DNS:        10.0.2.3
     *
     * Start QEMU with: -nic rtl8139,model=rtl8139
     * or:             -netdev user,id=n0 -device rtl8139,netdev=n0
     *
     * net_ip_from_str parses "10.0.2.15" to a uint32_t in little-endian form.
     */
    net_init(
        net_ip_from_str("10.0.2.15"),   /* Our IP    */
        net_ip_from_str("10.0.2.2"),    /* Gateway   */
        net_ip_from_str("255.255.255.0") /* Netmask   */
    );

    /* ── Ready ─────────────────────────────────────────────── */
    vga_puts_color("\n  All systems GO. Type 'help' for commands.\n", VGA_YELLOW);

    /* ── Phase 10: Open GUI shell window ───────────────────── */
    if (fb_available()) {
        /* Init mouse + GUI event system */
        mouse_init();
        mouse_set_bounds((int)fb_get_width(), (int)fb_get_height());
        gui_init();

        /* Create main terminal window */
        int win = wm_create(40, 60, 700, 500, "MyOS Terminal v0.11");
        if (win >= 0) {
            wm_term_print(win,
                "  MyOS v0.11 - GUI Shell\n"
                "  Mouse: drag title bars, click X to close\n"
                "  Shell: type 'calc' to open calculator\n\n"
                "  > ", COLOR_ACCENT);
        }
        int iwin = wm_create(760, 60, 240, 200, "System Info");
        if (iwin >= 0) {
            wm_term_print(iwin, "CPU:  x86 32-bit\n", COLOR_TEXT);
            wm_term_print(iwin, "Mode: Protected\n", COLOR_TEXT);
            wm_term_print(iwin, "RAM:  64 MB\n",     COLOR_TEXT);
            wm_term_print(iwin, "Net:  RTL8139\n",   COLOR_TEXT);
            wm_term_print(iwin, "FS:   FAT32\n",     COLOR_TEXT);
            wm_term_print(iwin, "GUI:  VBE 1024x768\n", COLOR_ACCENT);
            wm_term_print(iwin, "Mouse: PS/2", COLOR_ACCENT2);
        }
        /* Auto-open calculator */
        app_calc_open();
    }

    /* Print VGA text prompt */
    shell_print_prompt();

    /* ── Main idle loop ────────────────────────────────────────── */
    /* kernel_main becomes the idle task — it just yields forever.  */
    /* The shell runs as a separate process (shell_task).           */
    while (1) {
        if (fb_available()) {
            gui_tick();          /* Process mouse events, drag windows */
            app_calc_tick();     /* Handle calculator button clicks    */
        }
        scheduler_yield();
        __asm__ volatile ("hlt");
    }
}
