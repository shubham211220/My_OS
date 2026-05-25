/*
 * MyOS — TSS (Task State Segment) C implementation
 * File: kernel/gdt/tss.c
 *
 * The TSS is a hardware structure the x86 CPU reads automatically
 * during privilege-level transitions (Ring 3 → Ring 0).
 *
 * We only use the minimum required fields:
 *   - SS0:  kernel stack segment (always 0x10 = kernel data)
 *   - ESP0: kernel stack pointer (updated on each task switch)
 *   - IOPB: I/O Port Bitmap offset (set to sizeof(tss) = no IOPB)
 *
 * Everything else can be zero for a flat-memory kernel like ours.
 */

#include "tss.h"
#include "../kernel.h"

/* ── TSS structure — layout dictated by x86 hardware ────────── */
/*
 * __attribute__((packed)) is CRITICAL here.
 * The CPU accesses this by known offsets (ESP0 at byte 4, etc.)
 * Any compiler padding would shift those offsets and crash the system.
 */
typedef struct {
    uint32_t prev_tss;   /* Link to previous TSS (unused — 0)         */
    uint32_t esp0;       /* Kernel stack pointer for Ring 0           */
    uint32_t ss0;        /* Kernel stack segment for Ring 0 (= 0x10)  */
    uint32_t esp1;       /* Ring 1 stack (unused — 0)                 */
    uint32_t ss1;
    uint32_t esp2;       /* Ring 2 stack (unused — 0)                 */
    uint32_t ss2;
    uint32_t cr3;        /* Page directory (unused — 0 for now)       */
    uint32_t eip;        /* Saved EIP (hardware task switch — unused) */
    uint32_t eflags;
    uint32_t eax, ecx, edx, ebx;
    uint32_t esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iopb_offset; /* Offset to I/O bitmap (sizeof(tss) = no bitmap) */
} __attribute__((packed)) tss_entry_t;

/* ── The actual TSS — one global TSS for our kernel ─────────── */
static tss_entry_t tss;

/* ── Forward declarations ────────────────────────────────────── */
extern void tss_flush(void);                        /* In tss.asm   */
extern void gdt_set_gate(int, uint32_t, uint32_t,  /* In gdt.c     */
                          uint8_t, uint8_t);

/* ── tss_init: Set up the TSS and install it in the GDT ──────── */
void tss_init(uint32_t kernel_stack) {
    uint32_t tss_base  = (uint32_t)&tss;
    uint32_t tss_limit = tss_base + sizeof(tss_entry_t);

    /*
     * Install the TSS descriptor in GDT slot 5 (selector 0x28).
     *
     * TSS GDT descriptor flags:
     *   Access byte: 0xE9
     *     Bit 7:   Present    = 1
     *     Bits 5-6: DPL       = 3 (accessible from Ring 3 for INT 0x80)
     *     Bit 4:   S flag     = 0 (system descriptor, not code/data)
     *     Bits 0-3: Type      = 1001 = 32-bit Available TSS
     *
     *   Granularity byte: 0x00
     *     Bit 7: G = 0 (limit in bytes, not 4KB pages)
     *     Bit 6: D/B = 0
     *     Bit 5: L = 0
     *     Bit 4: AVL = 0
     *     Bits 0-3: limit bits 16-19
     */
    gdt_set_gate(5, tss_base, tss_limit, 0xE9, 0x00);

    /* Zero out the TSS */
    uint8_t* p = (uint8_t*)&tss;
    for (uint32_t i = 0; i < sizeof(tss_entry_t); i++) p[i] = 0;

    /*
     * Fill in the critical fields:
     *   SS0  = kernel data segment (0x10)
     *   ESP0 = top of kernel stack for this "process"
     *          (updated to the current process's kernel stack on each switch)
     *   IOPB = past end of TSS → no I/O permission bitmap
     *          → all I/O port access from Ring 3 raises a General Protection Fault
     */
    tss.ss0        = 0x10;                  /* Kernel data segment selector */
    tss.esp0       = kernel_stack;          /* Initial kernel stack         */
    tss.iopb_offset = sizeof(tss_entry_t); /* No IOPB                      */

    /* Load the TSS into the CPU's Task Register */
    tss_flush();

    vga_puts_color("  [TSS] ", VGA_CYAN);
    vga_puts("TSS installed (GDT slot 5, selector 0x28)\n");
}

/* ── tss_set_kernel_stack: Update ESP0 on each task switch ────── */
/*
 * Before switching to a user-mode process, we MUST update TSS.ESP0
 * to point to that process's kernel stack.
 *
 * Why? If that user process makes a syscall (INT 0x80), the CPU
 * will use TSS.ESP0 as the kernel stack. If we don't update it,
 * the CPU will use the wrong stack → kernel stack corruption.
 *
 * This is called by the scheduler right before IRET to Ring 3.
 */
void tss_set_kernel_stack(uint32_t stack_top) {
    tss.esp0 = stack_top;
}
