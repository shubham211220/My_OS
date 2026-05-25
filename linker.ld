/*
 * MyOS — Linker Script
 * File: linker.ld
 *
 * WHAT A LINKER SCRIPT DOES:
 *   After compiling, we have multiple object files (.o files):
 *     - kernel_entry.o  (from kernel_entry.asm)
 *     - kernel.o        (from kernel.c)
 *
 *   The LINKER combines them into one binary. Without a linker
 *   script, it doesn't know:
 *     1. Where in memory the binary will run (load address)
 *     2. Which section comes first (we NEED kernel_entry first!)
 *     3. How to arrange .text, .data, .bss sections
 *
 * THIS SCRIPT:
 *   - Sets the load address to 0x10000 (where stage2 loads us)
 *   - Puts kernel_entry.o's .text FIRST (so _start is at 0x10000)
 *   - Then the rest of .text (kernel.c code)
 *   - Then .data (initialized global variables)
 *   - Then .bss (uninitialized globals, zeroed out)
 *   - Entry point = _start (defined in kernel_entry.asm)
 */

ENTRY(_start)

SECTIONS
{
    . = 0x10000;

    .text :
    {
        build/kernel_entry.asm.o(.text)  /* Entry point MUST be first */
        *(.text)
        *(.text.*)
    }

    .rodata :
    {
        *(.rodata)
        *(.rodata.*)
    }

    .data :
    {
        *(.data)
        *(.data.*)
    }

    .bss :
    {
        bss_start = .;
        *(.bss)
        *(.bss.*)
        *(COMMON)
        bss_end = .;
    }

    /*
     * DISCARD sections that system GCC adds but we don't need.
     * Without this, these sections appear in the raw binary and
     * shift all code/data to wrong addresses → instant crash!
     *
     * Sections discarded:
     *   .note.*          - ELF build notes (ABI tag, GNU property)
     *   .eh_frame*       - Exception handling frames (C++ / GCC)
     *   .eh_frame_hdr    - Exception frame header
     *   .comment         - Compiler version string
     *   .gnu.attributes  - GNU ABI attributes
     */
    /DISCARD/ :
    {
        *(.note.*)
        *(.eh_frame)
        *(.eh_frame_hdr)
        *(.comment)
        *(.gnu.attributes)
        *(.gnu.version*)
        *(.rel.*)
        *(.rela.*)
        *(.dynamic)
        *(.dynsym)
        *(.dynstr)
        *(.hash)
        *(.gnu.hash)
    }
}
