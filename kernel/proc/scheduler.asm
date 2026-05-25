; =============================================================
; MyOS — Context Switch (Assembly)
; File: kernel/proc/scheduler.asm
;
; THE MOST IMPORTANT 20 LINES IN THE OS.
;
; This function performs the actual CPU context switch between
; two processes. It is the heart of multitasking.
;
; FUNCTION SIGNATURE (C calling convention):
;   void switch_context(uint32_t* old_esp, uint32_t new_esp);
;
; ARGUMENTS (on the stack when called from C):
;   [esp+4]  = old_esp  (pointer to save current ESP into)
;   [esp+8]  = new_esp  (ESP value to load for next process)
;
; HOW IT WORKS:
;
; SAVING (current process → old):
;   1. PUSHA saves all 8 general-purpose registers to the stack
;   2. We save ESP (stack pointer) to old->context.esp
;      Now the entire CPU state is frozen on the old stack
;
; LOADING (next process ← new):
;   3. Load new ESP from new->context.esp
;      Now we're on the NEW PROCESS'S STACK
;   4. POPA restores all 8 registers from the new stack
;   5. RET pops the return address = EIP of the new process
;      The new process resumes exactly where it left off!
;
; VISUAL (two stacks):
;
;  OLD PROCESS STACK (before switch):      NEW PROCESS STACK:
;  ┌────────────────────┐                  ┌────────────────────┐
;  │ return addr (EIP)  │ ← before pusha   │ return addr (EIP)  │
;  │ EDI                │ ← pusha          │ EDI                │
;  │ ESI                │                  │ ESI                │
;  │ EBP                │                  │ EBP                │
;  │ ESP                │                  │ ESP                │
;  │ EBX                │                  │ EBX                │
;  │ EDX                │                  │ EDX                │
;  │ ECX                │                  │ ECX                │
;  │ EAX                │ ← ESP saved here │ EAX                │ ← new ESP loaded
;  └────────────────────┘                  └────────────────────┘
;
; After "mov esp, [new_esp_ptr]", we're executing on the NEW stack.
; POPA restores the new process's registers. RET resumes its EIP.
;
; THE PROCESS NEVER KNOWS IT WAS PAUSED. Time just seems to stop
; for it while other processes run. This is the MAGIC of preemption.
;
; NOTE ABOUT EIP:
;   We don't explicitly save/restore EIP. Here's why:
;   When switch_context is CALLED, the CPU pushes the return address
;   (the EIP to resume at) onto the stack automatically (that's what
;   CALL does). So EIP is already saved on the stack.
;   PUSHA doesn't include EIP — but it's there, above the PUSHA data.
;   When we do POPA + RET on the new stack, RET pops that saved EIP.
; =============================================================

[bits 32]
[global switch_context]

; void switch_context(uint32_t* old_esp, uint32_t new_esp)
switch_context:
    ; ── Save current (old) process ───────────────────────────
    ;
    ; Stack layout on entry (before pusha):
    ;   ESP+0  → return address (pushed by CALL switch_context)
    ;   ESP+4  → arg1: pointer to old_esp field (uint32_t*)
    ;   ESP+8  → arg2: new_esp value             (uint32_t)
    ;
    ; We MUST read both arguments BEFORE pushing anything,
    ; because pusha will shift ESP by 32 bytes.

    mov eax, [esp + 4]      ; EAX = pointer to old->context.esp
    mov ebx, [esp + 8]      ; EBX = new process's ESP value
                            ; (save to EBX — pusha will preserve it... wait no)
                            ; Actually pusha overwrites nothing, it PUSHES copies.
                            ; But we're reading ABOVE esp — that's fine.

    pusha                   ; Save EAX,ECX,EDX,EBX,ESP,EBP,ESI,EDI (32 bytes)
                            ; ESP now = old ESP - 32

    ; Now save the old process's stack pointer
    ; EAX still = pointer to old->context.esp (pusha doesn't change EAX's source)
    ; BUT pusha PUSHED the value of EAX, not changed EAX. EAX is unchanged.
    mov [eax], esp          ; old->context.esp = current ESP (frozen stack top)

    ; ── Load next (new) process ───────────────────────────────
    ; EBX = new_esp (we loaded it BEFORE pusha, so it's still valid)
    ; But wait — pusha pushed EBX too! The value on the stack is EBX,
    ; but the register EBX still holds the value it had before pusha.
    ; Registers aren't modified by pusha — only the STACK is written to.
    mov esp, ebx            ; Switch to new process's stack!
                            ; From here we're on the NEW process's stack.

    popa                    ; Restore new process's registers from its stack
                            ; (EDI, ESI, EBP, ignored-ESP, EBX, EDX, ECX, EAX)

    ret                     ; Pop EIP from new process's stack — RESUME!
