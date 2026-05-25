; =============================================================
; MyOS — Stage 2 Bootloader (Phase 10 — VESA VBE)
; File: boot/stage2.asm
;
; WHAT'S NEW IN PHASE 10:
;   Before switching to Protected Mode, we use BIOS INT 0x10
;   to switch the video card into a VESA VBE graphics mode.
;
;   This gives us a LINEAR FRAMEBUFFER — a flat region of RAM
;   where each 4 bytes = one pixel (BGRX format).
;
;   After Protected Mode, the kernel can draw directly to that
;   framebuffer without any BIOS calls.
;
; VESA VBE MODE 0x118:
;   Resolution: 1024 × 768 × 32bpp (4 bytes per pixel)
;   Framebuffer: usually at physical 0xFD000000 (reported by BIOS)
;
; WHAT WE STORE for the kernel:
;   We write a small "BootInfo" structure at a fixed physical
;   address (0x7000) containing:
;     - Framebuffer physical address
;     - Width, Height, Pitch (bytes per row), bits-per-pixel
;   The kernel reads this at startup.
; =============================================================

[org 0x0500]    ; We're loaded at 0x0500
[bits 16]       ; Still in 16-bit Real Mode


; ─────────────────────────────────────────────────────────────
; ENTRY — Stage 2 starts here
; ─────────────────────────────────────────────────────────────
stage2_start:
    ; Reinitialize segments
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov sp, 0x7C00

    mov si, msg_stage2
    call print16

    ; ── STEP 1: Enable A20 Line ──────────────────────────────
    mov si, msg_a20
    call print16
    call enable_a20
    mov si, msg_ok
    call print16

    ; ── STEP 2: Set VESA VBE Graphics Mode ───────────────────
    ;
    ; We ask the BIOS to switch into a high-resolution graphics
    ; mode (VBE mode 0x118 = 1024x768x32bpp) using INT 10h,
    ; AX = 0x4F02.
    ;
    ; IMPORTANT:
    ;   - This MUST happen while still in Real Mode (BIOS access).
    ;   - The BIOS returns a VbeInfoBlock telling us where the
    ;     linear framebuffer is in physical memory.
    ;   - We save that info at 0x7000 for the kernel to read.
    ;
    ; VBE Mode number:
    ;   0x118 = 1024x768, 24bpp  (may not exist on all hardware)
    ;   0x141 = 1024x768, 32bpp  (QEMU supports this well)
    ;   We try 0x118 first; if your QEMU uses 0x141, adjust.
    ;
    ; Bit 14 (0x4000) = "Linear Framebuffer" flag.
    ; So actual mode value = 0x118 | 0x4000 = 0x4118
    ;   OR                  = 0x141 | 0x4000 = 0x4141
    ;
    mov si, msg_vbe
    call print16

    ; ── Query VBE mode info for mode 0x118 ───────────────────
    ; VBE function 0x4F01 — get mode info
    ; CX = mode number (without linear flag)
    ; ES:DI = pointer to a 256-byte ModeInfoBlock structure
    ;
    ; We'll store ModeInfoBlock at 0x7E00 temporarily
    mov ax, 0x4F01
    mov cx, 0x118           ; Query mode 0x118 (1024x768x24/32bpp)
    mov di, 0x7E00          ; ES:DI = 0x0000:0x7E00
    xor bx, bx
    mov es, bx
    int 0x10
    cmp ax, 0x004F          ; 0x004F = success
    jne .try_141            ; Try mode 0x141 if not supported

    ; ── Switch to mode 0x118 | LFB flag ──────────────────────
    mov ax, 0x4F02
    mov bx, 0x4118          ; mode 0x118 + linear framebuffer bit
    int 0x10
    cmp ax, 0x004F
    jne .try_141
    jmp .vbe_ok

.try_141:
    ; Try mode 0x141 (1024x768x32bpp — more common in QEMU)
    mov ax, 0x4F01
    mov cx, 0x141
    mov di, 0x7E00
    xor bx, bx
    mov es, bx
    int 0x10
    cmp ax, 0x004F
    jne .vbe_fail

    mov ax, 0x4F02
    mov bx, 0x4141
    int 0x10
    cmp ax, 0x004F
    jne .vbe_fail

.vbe_ok:
    ; ── Extract framebuffer info from ModeInfoBlock ───────────
    ;
    ; ModeInfoBlock layout (key fields, offset from 0x7E00):
    ;   +0x00  uint16_t ModeAttributes
    ;   +0x10  uint16_t BytesPerScanLine   (pitch)
    ;   +0x12  uint16_t XResolution        (width)
    ;   +0x14  uint16_t YResolution        (height)
    ;   +0x19  uint8_t  BitsPerPixel
    ;   +0x28  uint32_t PhysBasePtr        (linear framebuffer address!)
    ;
    ; We copy these into our BootInfo at 0x7000:
    ;   [0x7000+0]  uint32_t fb_addr    (framebuffer physical address)
    ;   [0x7000+4]  uint16_t width
    ;   [0x7000+6]  uint16_t height
    ;   [0x7000+8]  uint16_t pitch
    ;   [0x7000+10] uint8_t  bpp

    ; fb_addr = ModeInfoBlock[0x28..0x2B]
    mov eax, dword [0x7E28]     ; PhysBasePtr
    mov dword [0x7000], eax

    ; width = ModeInfoBlock[0x12..0x13]
    mov ax, word [0x7E12]
    mov word [0x7004], ax

    ; height = ModeInfoBlock[0x14..0x15]
    mov ax, word [0x7E14]
    mov word [0x7006], ax

    ; pitch = ModeInfoBlock[0x10..0x11] (BytesPerScanLine)
    mov ax, word [0x7E10]
    mov word [0x7008], ax

    ; bpp = ModeInfoBlock[0x19]
    mov al, byte [0x7E19]
    mov byte [0x700A], al

    ; Magic marker so kernel can verify BootInfo is valid
    mov dword [0x700C], 0xC0FFEE42

    mov si, msg_ok
    call print16
    jmp .vbe_done

.vbe_fail:
    ; VBE failed — fall back to VGA text mode (kernel handles this)
    mov si, msg_vbe_fail
    call print16
    ; Store zeros so kernel falls back to VGA text mode
    mov dword [0x7000], 0
    mov dword [0x700C], 0

.vbe_done:

    ; ── STEP 3: Load Kernel into memory at 0x10000 ───────────
    ;
    ; WHY LBA (not CHS)?
    ;   Old CHS addressing: sector number fits in 6 bits → max 63.
    ;   Our kernel is 126 sectors → sector 133 needed → CL overflow!
    ;
    ;   INT 13h AH=0x42 (Extended Read) uses a 64-bit LBA sector number.
    ;   Supported by all BIOSes since ~1994 including QEMU SeaBIOS.
    ;
    ; DISK ADDRESS PACKET (DAP) structure:
    ;   Offset 0: size of DAP (0x10 = 16 bytes)
    ;   Offset 1: reserved (0)
    ;   Offset 2: word  — number of sectors to read
    ;   Offset 4: dword — buffer (segment:offset) → 0x1000:0x0000 = 0x10000
    ;   Offset 8: qword — 64-bit LBA start sector (5 = where kernel starts)
    ;
    ; Kernel is placed at LBA 5 in the disk image (seek=5 in Makefile).
    ; We load 160 sectors = 80KB (enough for current 64KB kernel + growth).
    ;
    mov si, msg_kernel
    call print16

    ; Build the DAP on the stack
    ; Push in REVERSE order (stack grows down)
    push dword 0        ; LBA high 32 bits = 0
    push dword 5        ; LBA low  32 bits = sector 5
    push word  0x1000   ; Buffer segment = 0x1000
    push word  0x0000   ; Buffer offset  = 0x0000
    push word  160      ; Sectors to read = 160 (80KB)
    push word  0x0010   ; DAP size = 16, reserved = 0

    ; DS:SI → DAP (stack pointer = DAP address)
    mov si, sp
    push ds             ; save DS
    push ss
    pop  ds             ; DS = SS (point to stack)

    mov ah, 0x42        ; Extended Read
    mov dl, 0x80        ; Drive 0 (first hard disk)
    int 0x13

    pop  ds             ; restore DS
    add  sp, 16         ; clean up DAP from stack (8 words = 16 bytes)

    jc kernel_load_error

    ; Reset ES = 0
    xor ax, ax
    mov es, ax

    mov si, msg_ok
    call print16

    ; ── STEP 4: Set up GDT ───────────────────────────────────
    mov si, msg_gdt
    call print16
    lgdt [gdt_descriptor]
    mov si, msg_ok
    call print16

    ; ── STEP 5: Enter Protected Mode ─────────────────────────
    mov si, msg_pm
    call print16

    cli
    mov eax, cr0
    or eax, 0x1
    mov cr0, eax

    jmp 0x08:protected_mode_entry


; ─────────────────────────────────────────────────────────────
; ERROR HANDLERS (16-bit)
; ─────────────────────────────────────────────────────────────
kernel_load_error:
    mov si, msg_kerr
    call print16
    cli
.hang:
    hlt
    jmp .hang


; ─────────────────────────────────────────────────────────────
; FUNCTION: enable_a20
; ─────────────────────────────────────────────────────────────
enable_a20:
    in al, 0x92
    test al, 2
    jnz .done
    or al, 2
    and al, 0xFE
    out 0x92, al
.done:
    ret


; ─────────────────────────────────────────────────────────────
; FUNCTION: print16
; ─────────────────────────────────────────────────────────────
print16:
    push ax
    push bx
.loop:
    lodsb
    or al, al
    jz .done
    mov ah, 0x0E
    mov bh, 0
    int 0x10
    jmp .loop
.done:
    pop bx
    pop ax
    ret


; =============================================================
; GDT
; =============================================================
gdt_start:
gdt_null:
    dq 0
gdt_code:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10011010b
    db 11001111b
    db 0x00
gdt_data:
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10010010b
    db 11001111b
    db 0x00
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start

CODE_SEG equ gdt_code - gdt_start
DATA_SEG equ gdt_data - gdt_start


; =============================================================
; 32-BIT PROTECTED MODE
; =============================================================
[bits 32]

protected_mode_entry:
    mov ax, DATA_SEG
    mov ds, ax
    mov ss, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    mov ebp, 0x90000
    mov esp, ebp

    call 0x10000    ; Jump to kernel!

    cli
.halt:
    hlt
    jmp .halt


[bits 16]
msg_stage2  db 13, 10, '=== MyOS Stage 2 (Phase 10 - GUI) ===', 13, 10, 0
msg_a20     db '  [*] Enabling A20 line... ', 0
msg_vbe     db '  [*] Setting VESA VBE 1024x768... ', 0
msg_vbe_fail db 'FAIL (using text mode)', 13, 10, 0
msg_gdt     db '  [*] Loading GDT... ', 0
msg_pm      db '  [*] Entering Protected Mode...', 13, 10, 0
msg_kernel  db '  [*] Loading kernel... ', 0
msg_ok      db 'OK', 13, 10, 0
msg_kerr    db '  [!] ERROR: Kernel load failed!', 13, 10, 0
