; =============================================================
; MyOS — IDT ASM stubs
; File: kernel/idt/idt.asm
;
; WHY ASSEMBLY FOR INTERRUPTS?
;
;   When an interrupt fires, the CPU does NOT run a C function.
;   It jumps to whatever address is in the IDT gate.
;   The CPU automatically pushes: EIP, CS, EFLAGS (and optionally
;   SS, ESP on privilege change) onto the stack.
;
;   But C's calling convention expects arguments on the stack in
;   a specific way, and it expects certain registers to be preserved.
;
;   So we need ASSEMBLY STUBS that:
;     1. Save all registers (PUSHA + segment regs)
;     2. Push a pointer to the saved state (as argument to C)
;     3. Call our C handler (isr_handler or irq_handler)
;     4. Restore all registers (POPA + segment regs)
;     5. Return with IRET (not RET — IRET also restores EFLAGS+CS+EIP)
;
; EXCEPTION ERROR CODES:
;   Some CPU exceptions push an ERROR CODE onto the stack automatically.
;   Others do NOT. For consistency, our stubs that DON'T get an error
;   code push a dummy 0 so the stack layout is always identical.
;
;   Exceptions WITH error codes: 8, 10, 11, 12, 13, 14, 17
; =============================================================

[bits 32]

[extern isr_handler]    ; C function in idt.c
[extern irq_handler]    ; C function in idt.c

; ── MACRO: ISR stub WITHOUT error code ───────────────────────
; Creates a function named isrN that:
;   - Pushes dummy error code (0)
;   - Pushes interrupt number N
;   - Jumps to common handler
%macro ISR_NOERRCODE 1
global isr%1
isr%1:
    cli                 ; Disable interrupts (redundant for int gates, safe)
    push dword 0        ; Push dummy error code = 0
    push dword %1       ; Push interrupt number
    jmp isr_common_stub ; Jump to shared handler
%endmacro

; ── MACRO: ISR stub WITH error code ──────────────────────────
; CPU already pushed the error code — we just push the int number
%macro ISR_ERRCODE 1
global isr%1
isr%1:
    cli
    ; NOTE: no "push 0" here — CPU already pushed error code!
    push dword %1       ; Push interrupt number
    jmp isr_common_stub
%endmacro

; ── MACRO: IRQ stub ───────────────────────────────────────────
; Hardware IRQ N maps to interrupt (N + 32)
%macro IRQ 2
global irq%1
irq%1:
    cli
    push dword 0        ; No error code for IRQs
    push dword %2       ; Interrupt number (32 + irq number)
    jmp irq_common_stub
%endmacro

; ── CPU Exception stubs (INT 0–20) ───────────────────────────
ISR_NOERRCODE 0     ; #DE Divide by Zero
ISR_NOERRCODE 1     ; #DB Debug
ISR_NOERRCODE 2     ;     NMI
ISR_NOERRCODE 3     ; #BP Breakpoint
ISR_NOERRCODE 4     ; #OF Overflow
ISR_NOERRCODE 5     ; #BR Bound Range Exceeded
ISR_NOERRCODE 6     ; #UD Invalid Opcode
ISR_NOERRCODE 7     ; #NM Device Not Available
ISR_ERRCODE   8     ; #DF Double Fault          (has error code)
ISR_NOERRCODE 9     ;     Coprocessor Overrun
ISR_ERRCODE   10    ; #TS Invalid TSS           (has error code)
ISR_ERRCODE   11    ; #NP Segment Not Present   (has error code)
ISR_ERRCODE   12    ; #SS Stack Fault           (has error code)
ISR_ERRCODE   13    ; #GP General Protection    (has error code)
ISR_ERRCODE   14    ; #PF Page Fault            (has error code)
ISR_NOERRCODE 15    ;     Reserved
ISR_NOERRCODE 16    ; #MF x87 FPU Error
ISR_ERRCODE   17    ; #AC Alignment Check       (has error code)
ISR_NOERRCODE 18    ; #MC Machine Check
ISR_NOERRCODE 19    ; #XF SIMD FP Exception
ISR_NOERRCODE 20    ; #VE Virtualization

; ── Hardware IRQ stubs (IRQ 0–15 → INT 32–47) ────────────────
IRQ  0, 32    ; Timer (PIT)
IRQ  1, 33    ; Keyboard
IRQ  2, 34    ; Cascade
IRQ  3, 35    ; COM2
IRQ  4, 36    ; COM1
IRQ  5, 37    ; LPT2
IRQ  6, 38    ; Floppy
IRQ  7, 39    ; LPT1
IRQ  8, 40    ; CMOS RTC
IRQ  9, 41    ; Free
IRQ 10, 42    ; Free
IRQ 11, 43    ; Free
IRQ 12, 44    ; PS/2 Mouse
IRQ 13, 45    ; FPU
IRQ 14, 46    ; ATA Primary
IRQ 15, 47    ; ATA Secondary


; ── ISR Common Stub ───────────────────────────────────────────
; Shared handler for ALL CPU exceptions.
; At this point the stack looks like:
;   [ESP+0]  = interrupt number  (we pushed this)
;   [ESP+4]  = error code        (CPU or dummy 0)
;   [ESP+8]  = EIP               (CPU pushed on exception)
;   [ESP+12] = CS                (CPU pushed)
;   [ESP+16] = EFLAGS            (CPU pushed)
isr_common_stub:
    pusha               ; Push EAX,ECX,EDX,EBX,ESP,EBP,ESI,EDI (all GP regs)

    ; Save data segment (may be important if we ever switch segments)
    mov ax, ds
    push eax            ; Save DS

    ; Load kernel data segment (in case we interrupted user code)
    mov ax, 0x10        ; Kernel data segment selector
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Pass pointer to the saved registers as argument to C function
    ; ESP now points to the top of our saved state (registers_t struct)
    push esp            ; Push pointer to registers as argument

    call isr_handler    ; Call C exception handler

    add esp, 4          ; Clean up the argument we pushed

    ; Restore everything
    pop eax             ; Restore DS
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    popa                ; Restore all GP registers
    add esp, 8          ; Skip error code and interrupt number we pushed

    iret                ; Return from interrupt (restores EIP, CS, EFLAGS)


; ── IRQ Common Stub ───────────────────────────────────────────
; Same as ISR stub but calls irq_handler instead
irq_common_stub:
    pusha

    mov ax, ds
    push eax

    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    push esp
    call irq_handler
    add esp, 4

    pop eax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    popa
    add esp, 8
    iret


; ── IDT Load ──────────────────────────────────────────────────
[global idt_load]
; void idt_load(uint32_t idtr_address)
idt_load:
    mov eax, [esp+4]    ; Get argument (address of idtr_t)
    lidt [eax]          ; Load IDTR
    sti                 ; Enable interrupts! (was disabled since stage2)
    ret
