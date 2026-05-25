; =============================================================
; MyOS — Jump to User Mode (Ring 3)  [CLEAN VERSION]
; File: kernel/syscall/usermode.asm
;
; Uses IRET to drop from Ring 0 → Ring 3.
; We carefully preserve the entry point through the EFLAGS
; manipulation by using only EBX (not EAX).
;
; void jump_to_usermode(uint32_t entry, uint32_t user_stack)
;   arg1 (entry)      at [esp+4]
;   arg2 (user_stack) at [esp+8]
; =============================================================

[bits 32]
[global jump_to_usermode]

jump_to_usermode:
    ; Read BOTH arguments before touching the stack at all
    mov ebx, [esp + 4]      ; EBX = entry point (preserved through EFLAGS work)
    mov ecx, [esp + 8]      ; ECX = user stack

    ; Load user data segments into DS/ES/FS/GS
    ; (IRET will set SS automatically from the frame we push)
    mov ax, 0x23            ; 0x20 (GDT user data) | RPL=3
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Build the IRET frame on the kernel stack.
    ; IRET pops in this order: EIP, CS, EFLAGS, ESP, SS
    ; So we push in REVERSE: SS first, EIP last (closest to top).

    push 0x23               ; SS  = user data segment (Ring 3)
    push ecx                ; ESP = top of user stack

    ; Push EFLAGS with IF=1 (enable interrupts in user mode)
    ; Using EAX here is fine — EBX still holds entry point
    pushf                   ; Push current EFLAGS
    pop eax                 ; Pop into EAX to manipulate
    or eax, 0x200           ; Bit 9 = IF (Interrupt Flag) — MUST be set!
    push eax                ; Push modified EFLAGS back

    push 0x1B               ; CS  = user code segment (Ring 3)
    push ebx                ; EIP = user program entry point (from EBX — safe!)

    iret                    ; 🚀 DROP TO RING 3!
