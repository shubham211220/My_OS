/*
 * User-space linker script for MyOS ELF binaries.
 * File: userland/user.ld
 *
 * Links user programs to start at virtual address 0x00400000 (4MB).
 *
 * WHY 0x00400000?
 *   - Avoids the null page (0x000000 — kept unmapped to catch null dereferences)
 *   - Below the kernel (which lives at 0xC0000000+)
 *   - A common ELF base address (Linux uses 0x08048000, we use 0x00400000)
 *
 * SECTIONS:
 *   .text   — executable code (read + execute)
 *   .rodata — read-only data (string literals, const arrays)
 *   .data   — initialized read/write data (global variables with values)
 *   .bss    — uninitialized data (global variables, zero-filled by loader)
 *
 * The kernel's ELF loader reads PT_LOAD program headers and maps
 * each section into the process's address space.
 *
 * ENTRY POINT:
 *   _start (from crt0.c) — ELF standard entry point symbol.
 */

ENTRY(_start)

SECTIONS {
    /* Load address: 4MB */
    . = 0x00400000;

    /* Code section */
    .text : {
        *(.text*)
    }

    /* Read-only data (string literals, etc.) */
    .rodata : {
        *(.rodata*)
    }

    /* Initialized data */
    .data : {
        *(.data*)
    }

    /* Uninitialized data — BSS */
    /* NOTE: The ELF loader zero-fills this region (p_memsz > p_filesz) */
    .bss : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    }

    /* Discard debug info and other unneeded sections */
    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.debug*)
    }
}
