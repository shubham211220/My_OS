; =============================================================
; MyOS — Task State Segment (TSS)
; File: kernel/gdt/tss.asm
;
; ═══════════════════════════════════════════════════════════
; WHAT IS THE TSS?
;
; The x86 CPU has 4 privilege levels (rings 0–3).
; We use:
;   Ring 0 = Kernel mode  (full CPU access)
;   Ring 3 = User mode    (restricted, can't touch hardware)
;
; When a user-mode program makes a SYSTEM CALL (INT 0x80),
; the CPU must switch from Ring 3 → Ring 0.
;
; PROBLEM: The CPU needs to find the KERNEL STACK when entering
; Ring 0. User-mode code has its own stack — we can't use it
; for kernel operations (security + reliability).
;
; SOLUTION: The TSS (Task State Segment) tells the CPU:
;   "When switching to Ring 0, load this ESP and SS
;    as the new kernel stack."
;
; TSS LAYOUT (important fields for us):
;   Offset 4:  ESP0  — Kernel stack pointer (Ring 0 stack)
;   Offset 8:  SS0   — Kernel stack segment (Ring 0 stack segment)
;   Offset 100: IOPB offset — I/O permission bitmap
;
; GDT ENTRY FOR TSS:
;   The TSS needs its own descriptor in the GDT.
;   We added a slot for it (selector = 0x28 = GDT entry 5).
;   The descriptor type is 0x89 (32-bit TSS, present, not busy).
;
; LOADING THE TSS:
;   After setting up the GDT entry, we use LTR (Load Task Register)
;   to tell the CPU: "This GDT entry IS the current TSS."
;
; ═══════════════════════════════════════════════════════════
; HOW INT 0x80 (SYSCALL) WORKS:
;
;   User program (Ring 3):
;     mov eax, 4        ; syscall number (sys_write)
;     mov ebx, 1        ; arg1 (fd = stdout)
;     mov ecx, msg_ptr  ; arg2 (buffer)
;     mov edx, msg_len  ; arg3 (length)
;     int 0x80          ; TRAP to kernel
;
;   CPU hardware automatically:
;     1. Checks IDT entry 0x80 — finds our handler
;     2. Looks in TSS for Ring 0 ESP and SS
;     3. Switches to kernel stack
;     4. Pushes user SS, ESP, EFLAGS, CS, EIP onto kernel stack
;     5. Jumps to our syscall handler (IDT entry 0x80)
;
;   Our kernel:
;     6. Reads EAX → syscall number
;     7. Dispatches to the right function (sys_write, etc.)
;     8. Puts return value in EAX
;     9. IRET: restores user SS, ESP, EFLAGS, CS, EIP
;     10. User program resumes — sees result in EAX
;
; ═══════════════════════════════════════════════════════════
; SEGMENT SELECTORS FOR USER MODE:
;
;   GDT entry 0: Null descriptor
;   GDT entry 1: Kernel code  (selector 0x08, Ring 0)
;   GDT entry 2: Kernel data  (selector 0x10, Ring 0)
;   GDT entry 3: User code    (selector 0x18, Ring 3) → 0x1B with RPL=3
;   GDT entry 4: User data    (selector 0x20, Ring 3) → 0x23 with RPL=3
;   GDT entry 5: TSS          (selector 0x28)
;
;   RPL (Requested Privilege Level) = bottom 2 bits of selector
;   0x1B = 0x18 | 3 (user code, ring 3)
;   0x23 = 0x20 | 3 (user data, ring 3)
; =============================================================

[bits 32]
[global tss_flush]

; void tss_flush(void)
; Load the TSS selector into the Task Register (TR)
tss_flush:
    mov ax, 0x2B        ; TSS selector = 0x28, RPL = 3 → 0x2B
                        ; (We need RPL=3 for user-mode TSS access)
    ltr ax              ; Load Task Register with TSS selector
    ret
