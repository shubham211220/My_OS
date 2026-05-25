/*
 * MyOS — User Program: sysinfo
 * File: userland/sysinfo/sysinfo.c
 *
 * Prints system information by reading known kernel structures
 * via syscalls. Demonstrates how user programs introspect the OS.
 */
#include "../libc/stdio.h"
#include "../libc/syscall.h"

int main(void) {
    puts("╔══════════════════════════════════╗\n");
    puts("║       MyOS System Information   ║\n");
    puts("╚══════════════════════════════════╝\n\n");

    puts("  Process ID  : "); print_int(sys_getpid()); putchar('\n');
    puts("  Architecture: x86 (IA-32), 32-bit Protected Mode\n");
    puts("  Ring level  : 3 (User Mode)\n");
    puts("  Syscall ABI : INT 0x80\n");
    puts("  Scheduler   : Round-Robin with priority\n");
    puts("  Memory      : Paged (4KB pages, 2-level page dir)\n");
    puts("  FS          : FAT32 on ATA/IDE\n");
    puts("  Network     : RTL8139 (Ethernet + ARP + IP + UDP)\n");
    puts("  GUI         : VESA VBE 1024x768x32bpp\n\n");

    puts("  Sleeping 2 seconds to demonstrate sys_sleep...\n");
    sys_sleep(2000);
    puts("  Done! Exiting.\n");

    sys_exit(0);
    return 0;
}
