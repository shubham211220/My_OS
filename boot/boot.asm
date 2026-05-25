; =============================================================
; MyOS — Stage 1 Bootloader (Updated for Phase 2)
; File: boot/boot.asm
;
; WHAT CHANGED FROM PHASE 1:
;   Now instead of just printing and halting, we:
;   1. Print a small status message
;   2. Load Stage 2 from disk (sectors 2-5) into 0x0500
;   3. Jump to Stage 2
;
; Stage 2 will handle: A20, GDT, Protected Mode, kernel loading
; =============================================================

[org 0x7C00]
[bits 16]

; ── Segment and stack setup ──────────────────────────────────
start:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00

    ; Save the boot drive number.
    ; BIOS puts the boot drive number in DL before jumping to us.
    ; 0x00 = floppy, 0x80 = first hard disk
    ; We save it so Stage 2 can use the same drive to read the kernel.
    mov [BOOT_DRIVE], dl

    ; Print loading message
    mov si, msg_loading
    call print_string

    ; ── Load Stage 2 from disk ──────────────────────────────
    ; We'll load Stage 2 starting at memory address 0x0500.
    ; Stage 2 is 4 sectors (4 × 512 = 2048 bytes) starting at sector 2.
    ;
    ; BIOS Disk Read: INT 13h, AH=02h
    ;   AH = 02h          (read sectors function)
    ;   AL = 4            (read 4 sectors)
    ;   CH = 0            (cylinder 0)
    ;   CL = 2            (start at sector 2; sector 1 = us)
    ;   DH = 0            (head 0)
    ;   DL = boot drive   (same drive we booted from)
    ;   ES:BX = 0x0000:0x0500  (load to address 0x0500)

    mov bx, 0x0500      ; BX = offset where we load Stage 2
    mov ah, 0x02        ; Function: read sectors
    mov al, 4           ; Read 4 sectors (enough for stage2)
    mov ch, 0           ; Cylinder 0
    mov cl, 2           ; Start at sector 2 (sector 1 = MBR = us)
    mov dh, 0           ; Head 0
    mov dl, [BOOT_DRIVE]; Use saved boot drive
    int 0x13            ; BIOS disk interrupt

    ; Check if read succeeded
    ; CF (Carry Flag) is set on error by INT 13h
    jc disk_error       ; Jump if Carry Flag set (error occurred)

    mov si, msg_ok
    call print_string

    ; Jump to Stage 2!
    jmp 0x0000:0x0500   ; Far jump: CS=0, IP=0x0500


; ── Error handler ─────────────────────────────────────────────
disk_error:
    mov si, msg_disk_err
    call print_string
    cli
.hang:
    hlt
    jmp .hang


; ── Print function (same as Phase 1) ─────────────────────────
print_string:
    push ax
    push bx
.loop:
    lodsb
    or al, al
    jz .done
    mov ah, 0x0E
    mov bh, 0x00
    int 0x10
    jmp .loop
.done:
    pop bx
    pop ax
    ret


; ── Data ──────────────────────────────────────────────────────
BOOT_DRIVE   db 0
msg_loading  db 'MyOS Stage 1: Loading Stage 2...', 13, 10, 0
msg_ok       db 'Stage 2 loaded. Jumping...', 13, 10, 0
msg_disk_err db 'ERROR: Disk read failed!', 13, 10, 0


; ── Boot signature ────────────────────────────────────────────
times 510 - ($ - $$) db 0
dw 0xAA55
