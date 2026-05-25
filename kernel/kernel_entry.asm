; =============================================================
; MyOS — Kernel Entry Point
; File: kernel/kernel_entry.asm
;
; WHY THIS FILE EXISTS:
;   When our kernel binary is loaded and jumped to, the CPU
;   expects machine code immediately. We cannot jump directly
;   into a C function because:
;     1. C functions need a proper stack
;     2. The linker may not put kernel_main() first in the binary
;     3. We need to pass a clean state to C
;
;   This ASM file is the FIRST thing in our kernel binary.
;   It sets up what C needs, then calls kernel_main().
;
; LINKER NOTE:
;   Our linker script (linker.ld) ensures this file's .text
;   section comes FIRST in the output binary at 0x10000.
; =============================================================

[bits 32]
[extern kernel_main]
[extern bss_start]
[extern bss_end]

section .text
global _start

_start:
    ; ── 1. Reset all data segment registers ──────────────────
    mov ax, 0x10        ; DATA_SEG from GDT (set up in stage2)
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000    ; Set stack top (grows downward)

    ; ── 2. Zero the BSS section ───────────────────────────────
    ; BSS = uninitialized globals. The CPU starts with random RAM.
    ; We must zero BSS so that static variables start at 0.
    ; Without this: any global like g_windows[] has garbage → crash!
    mov edi, bss_start
    mov ecx, bss_end
    sub ecx, edi        ; ECX = size of BSS in bytes
    xor eax, eax        ; EAX = 0
    rep stosb           ; memset(bss_start, 0, bss_size)

    ; ── 3. Call the C kernel ──────────────────────────────────
    call kernel_main

    ; kernel_main should never return.
    cli
.hang:
    hlt
    jmp .hang

