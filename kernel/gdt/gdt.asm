; =============================================================
; MyOS — GDT Flush (Assembly helper)
; File: kernel/gdt/gdt.asm
;
; WHY THIS FILE EXISTS:
;   After we rebuild the GDT in C (gdt.c), we need to:
;     1. Run LGDT to load the new GDTR
;     2. Reload ALL segment registers with new selectors
;
;   We cannot reload CS (Code Segment) with a simple MOV.
;   The ONLY way to reload CS in Protected Mode is a FAR JUMP.
;   That requires assembly.
;
; SEGMENT SELECTORS:
;   Selector = GDT index × 8 | TI | RPL
;   TI=0 (use GDT), RPL=0 (ring 0)
;   Entry 0 = 0x00 (null)
;   Entry 1 = 0x08 (kernel code)
;   Entry 2 = 0x10 (kernel data)
;   Entry 3 = 0x18 (user code)
;   Entry 4 = 0x20 (user data)
; =============================================================

[bits 32]
[global gdt_flush]  ; Export so gdt.c can call it

; void gdt_flush(uint32_t gdtr_address);
; Called from C — argument is on the stack at [esp+4]
gdt_flush:
    ; Load argument: address of GDTR structure
    mov eax, [esp+4]    ; EAX = pointer to gdtr_t

    ; Load the new GDT
    lgdt [eax]          ; Tell CPU: "new GDT is here"

    ; Reload data segment registers
    ; 0x10 = selector for kernel data segment (entry 2)
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    ; Reload CS with a far jump
    ; The label after the colon is the target instruction.
    ; 0x08 = selector for kernel code segment (entry 1)
    ; This flushes the instruction pipeline.
    jmp 0x08:.flush

.flush:
    ret     ; Return to gdt_init() in gdt.c
