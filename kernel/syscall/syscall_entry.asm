; =============================================================
; MyOS — Syscall Interrupt Handler (INT 0x80)
; File: kernel/syscall/syscall_entry.asm
;
; This is the GATE between user mode (Ring 3) and kernel mode (Ring 0).
;
; USER PROGRAM CALLING CONVENTION (Linux-compatible):
;   EAX = syscall number
;   EBX = argument 1
;   ECX = argument 2
;   EDX = argument 3
;   ESI = argument 4
;   EDI = argument 5
;
;   After syscall: EAX = return value (negative = error code)
;
; WHAT THE CPU DOES ON INT 0x80:
;   1. Looks up IDT entry 0x80
;   2. Sees it's a ring-3-accessible gate (DPL=3)
;   3. Checks TSS for Ring 0 stack (SS0/ESP0)
;   4. Switches to kernel stack
;   5. Pushes: SS, ESP, EFLAGS, CS, EIP  (user's registers)
;   6. Jumps to our handler below
;
; Stack on entry to syscall_entry:
;   [ESP+0]  = (nothing — no error code for software INT)
;   [ESP+0]  = EIP    (user's return address)
;   [ESP+4]  = CS     (user code segment = 0x1B)
;   [ESP+8]  = EFLAGS
;   [ESP+12] = ESP    (user's stack — only if privilege change occurred)
;   [ESP+16] = SS     (user's stack segment = 0x23)
; =============================================================

[bits 32]
[extern syscall_handler]    ; C function in syscall.c
[global syscall_entry]

syscall_entry:
    ; ── Save user-mode registers ─────────────────────────────
    ; We must preserve all registers that the C ABI considers
    ; "caller-saved" AND the syscall arguments (EBX, ECX, EDX, ESI, EDI)
    pusha               ; Save all 8 general-purpose registers

    ; Save user-mode data segment
    push ds
    push es
    push fs
    push gs

    ; Load kernel data segment (in case user used different DS)
    mov ax, 0x10        ; Kernel data segment selector
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; ── Build syscall_regs_t on the stack ───────────────────
    ; At this point ESP points to the bottom of our saved state.
    ; We pass it to syscall_handler() as a pointer.
    push esp            ; Argument: pointer to saved registers

    call syscall_handler ; Call C handler — returns value in EAX

    ; The return value from syscall_handler() is in EAX.
    ; We need to store it in the saved EAX on the stack
    ; so that when we POPA, EAX gets the syscall return value.
    ;
    ; Stack after call: [saved_regs pointer] is at [esp].
    ; After add esp,4, we're back to [gs, fs, es, ds, regs...].
    ;
    ; The saved EAX position in PUSHA frame:
    ; PUSHA pushes: EAX ECX EDX EBX ESP EBP ESI EDI
    ; So from current ESP (after add), EAX is at [esp + 4*4] = [esp+16]
    ; Wait — after pop ds/es/fs/gs (4 pops = 16 bytes) + pusha (32 bytes)
    ; Let's track carefully:
    ;   ESP points to: [gs][fs][es][ds][edi][esi][ebp][esp][ebx][edx][ecx][eax][eip][cs][eflags][user_esp][user_ss]
    ;   After push esp (syscall arg): add esp,4 removes it.

    add esp, 4          ; Remove the 'push esp' argument we passed

    ; Store syscall return value into saved EAX slot
    ; Current stack from top: gs, fs, es, ds, edi, esi, ebp, (esp), ebx, edx, ecx, eax
    ; EAX is at offset: 4+4+4+4 (segment regs) + 4*7 (edi through ecx) = 16 + 28 = 44
    mov [esp + 44], eax ; Overwrite saved EAX with return value

    ; ── Restore user-mode registers ──────────────────────────
    pop gs
    pop fs
    pop es
    pop ds

    popa                ; Restore EAX (now has return value), ECX, EDX, etc.

    iret                ; Return to user mode:
                        ; Pops EIP, CS (Ring 3), EFLAGS, ESP, SS (Ring 3)
                        ; CPU switches back to Ring 3 automatically
