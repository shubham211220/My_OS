/*
 * MyOS — IDT (Interrupt Descriptor Table)
 * File: kernel/idt/idt.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS AN INTERRUPT?
 *
 * An interrupt is a SIGNAL that stops the CPU from what it's
 * doing and runs a special handler function. There are 3 kinds:
 *
 *   1. EXCEPTIONS (INT 0–31, CPU-generated):
 *      Triggered by the CPU when something goes wrong:
 *        #0  Divide by Zero
 *        #6  Invalid Opcode (unknown instruction)
 *        #8  Double Fault (fault while handling a fault!)
 *        #13 General Protection Fault (memory violation)
 *        #14 Page Fault (accessed unmapped memory)
 *
 *   2. HARDWARE INTERRUPTS / IRQs (INT 32–47, from PIC):
 *      Triggered by hardware devices:
 *        IRQ0 (INT 32): System Timer (PIT)
 *        IRQ1 (INT 33): Keyboard
 *        IRQ3 (INT 35): Serial COM2
 *        IRQ4 (INT 36): Serial COM1
 *        IRQ14 (INT 46): ATA Primary (hard disk)
 *
 *   3. SOFTWARE INTERRUPTS (INT 0x80):
 *      Programs use these to request OS services (system calls).
 *      Linux uses INT 0x80. Windows uses INT 0x2E.
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS THE IDT?
 *
 * The IDT is a table of 256 entries (one per interrupt number).
 * Each entry points to an INTERRUPT SERVICE ROUTINE (ISR) —
 * the function that handles that interrupt.
 *
 * When interrupt N occurs:
 *   1. CPU saves current state (pushes registers to stack)
 *   2. CPU looks up IDT[N]
 *   3. CPU jumps to the handler function
 *   4. Handler runs, then returns with IRET
 *   5. CPU restores state and continues where it was
 *
 * ═══════════════════════════════════════════════════════════
 * IDT ENTRY STRUCTURE (8 bytes):
 *
 *   Bits 0-15:  Offset low (low 16 bits of handler address)
 *   Bits 16-31: Segment selector (0x08 = kernel code segment)
 *   Bits 32-39: Reserved (must be 0)
 *   Bits 40-47: Type and attributes:
 *                 Bit 47: Present (must be 1)
 *                 Bits 45-46: DPL (ring level)
 *                 Bit 44: 0 for interrupt/trap gates
 *                 Bits 40-43: Gate type:
 *                   0xE = 32-bit Interrupt Gate (disables interrupts on entry)
 *                   0xF = 32-bit Trap Gate (doesn't disable interrupts)
 *   Bits 48-63: Offset high (high 16 bits of handler address)
 */

#include "idt.h"
#include "../kernel.h"

/* ── IDT Entry Structure ───────────────────────────────────── */
typedef struct {
    uint16_t offset_low;    /* Handler address bits 0-15  */
    uint16_t selector;      /* GDT code segment selector  */
    uint8_t  reserved;      /* Always 0                   */
    uint8_t  type_attr;     /* Type and attribute flags   */
    uint16_t offset_high;   /* Handler address bits 16-31 */
} __attribute__((packed)) idt_entry_t;

/* ── IDTR Structure ────────────────────────────────────────── */
typedef struct {
    uint16_t size;          /* Size of IDT - 1 */
    uint32_t address;       /* Address of IDT  */
} __attribute__((packed)) idtr_t;

/* ── Type attribute constants ──────────────────────────────── */
#define IDT_INTERRUPT_GATE  0x8E    /* Present=1, DPL=0, Type=0xE (32-bit interrupt) */
#define IDT_TRAP_GATE       0x8F    /* Present=1, DPL=0, Type=0xF (32-bit trap) */
#define IDT_USER_GATE       0xEE    /* Present=1, DPL=3, Type=0xE (user callable) */

/* ── IDT Table ─────────────────────────────────────────────── */
#define IDT_ENTRIES 256
static idt_entry_t idt[IDT_ENTRIES];
static idtr_t idtr;

/* ── ISR stubs (defined in idt.asm) ───────────────────────── */
/* CPU Exceptions (0-31) */
extern void isr0(void);   /* Divide by Zero         */
extern void isr1(void);   /* Debug                  */
extern void isr2(void);   /* Non-Maskable Interrupt */
extern void isr3(void);   /* Breakpoint             */
extern void isr4(void);   /* Overflow               */
extern void isr5(void);   /* Bound Range Exceeded   */
extern void isr6(void);   /* Invalid Opcode         */
extern void isr7(void);   /* Device Not Available   */
extern void isr8(void);   /* Double Fault           */
extern void isr9(void);   /* Coprocessor Segment Overrun */
extern void isr10(void);  /* Invalid TSS            */
extern void isr11(void);  /* Segment Not Present    */
extern void isr12(void);  /* Stack-Segment Fault    */
extern void isr13(void);  /* General Protection     */
extern void isr14(void);  /* Page Fault             */
extern void isr15(void);  /* Reserved               */
extern void isr16(void);  /* x87 FPU Error          */
extern void isr17(void);  /* Alignment Check        */
extern void isr18(void);  /* Machine Check          */
extern void isr19(void);  /* SIMD FP Exception      */
extern void isr20(void);  /* Virtualization         */

/* Hardware IRQs remapped to INT 32-47 */
extern void irq0(void);   /* Timer (PIT)            */
extern void irq1(void);   /* Keyboard               */
extern void irq2(void);   /* Cascade (internal)     */
extern void irq3(void);   /* COM2                   */
extern void irq4(void);   /* COM1                   */
extern void irq5(void);   /* LPT2                   */
extern void irq6(void);   /* Floppy                 */
extern void irq7(void);   /* LPT1                   */
extern void irq8(void);   /* CMOS RTC               */
extern void irq9(void);   /* Free                   */
extern void irq10(void);  /* Free                   */
extern void irq11(void);  /* Free                   */
extern void irq12(void);  /* PS/2 Mouse             */
extern void irq13(void);  /* FPU                    */
extern void irq14(void);  /* ATA Primary            */
extern void irq15(void);  /* ATA Secondary          */

/* ── Helper: Set one IDT entry ────────────────────────────── */
static void idt_set_gate(uint8_t num, uint32_t handler,
                          uint16_t selector, uint8_t type_attr) {
    idt[num].offset_low  = (handler & 0xFFFF);
    idt[num].offset_high = (handler >> 16) & 0xFFFF;
    idt[num].selector    = selector;
    idt[num].reserved    = 0;
    idt[num].type_attr   = type_attr;
}

/* Loaded by idt_load in idt.asm */
extern void idt_load(uint32_t idtr_address);

/* ── idt_init: Set up all 256 IDT entries ──────────────────── */
void idt_init(void) {
    /* CPU Exception handlers (ISRs 0-20) */
    idt_set_gate(0,  (uint32_t)isr0,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(1,  (uint32_t)isr1,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(2,  (uint32_t)isr2,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(3,  (uint32_t)isr3,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(4,  (uint32_t)isr4,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(5,  (uint32_t)isr5,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(6,  (uint32_t)isr6,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(7,  (uint32_t)isr7,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(8,  (uint32_t)isr8,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(9,  (uint32_t)isr9,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(10, (uint32_t)isr10, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(11, (uint32_t)isr11, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(12, (uint32_t)isr12, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(13, (uint32_t)isr13, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(14, (uint32_t)isr14, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(15, (uint32_t)isr15, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(16, (uint32_t)isr16, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(17, (uint32_t)isr17, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(18, (uint32_t)isr18, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(19, (uint32_t)isr19, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(20, (uint32_t)isr20, 0x08, IDT_INTERRUPT_GATE);

    /* Hardware IRQ handlers (IRQ0-15 mapped to INT 32-47) */
    idt_set_gate(32, (uint32_t)irq0,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(33, (uint32_t)irq1,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(34, (uint32_t)irq2,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(35, (uint32_t)irq3,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(36, (uint32_t)irq4,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(37, (uint32_t)irq5,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(38, (uint32_t)irq6,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(39, (uint32_t)irq7,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(40, (uint32_t)irq8,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(41, (uint32_t)irq9,  0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(42, (uint32_t)irq10, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(43, (uint32_t)irq11, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(44, (uint32_t)irq12, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(45, (uint32_t)irq13, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(46, (uint32_t)irq14, 0x08, IDT_INTERRUPT_GATE);
    idt_set_gate(47, (uint32_t)irq15, 0x08, IDT_INTERRUPT_GATE);

    /* Load the IDTR */
    idtr.size    = sizeof(idt) - 1;
    idtr.address = (uint32_t)&idt;
    idt_load((uint32_t)&idtr);
}

/* ── idt_register_syscall: Public wrapper for user-mode INT gates ── */
/* DPL=3 means Ring 3 code can trigger this interrupt (needed for    */
/* INT 0x80 syscalls). Using static idt_set_gate() internally.       */
void idt_register_syscall(uint8_t num, uint32_t handler) {
    idt_set_gate(num, handler, 0x08, IDT_USER_GATE);
}

/* ── Exception names for printing ─────────────────────────── */
static const char* exception_names[] = {
    "Division by Zero",       "Debug",
    "Non-Maskable Interrupt", "Breakpoint",
    "Overflow",               "Bound Range Exceeded",
    "Invalid Opcode",         "Device Not Available",
    "Double Fault",           "Coprocessor Segment Overrun",
    "Invalid TSS",            "Segment Not Present",
    "Stack-Segment Fault",    "General Protection Fault",
    "Page Fault",             "Reserved",
    "x87 FPU Error",          "Alignment Check",
    "Machine Check",          "SIMD FP Exception",
    "Virtualization"
};



/* ── Exception handler (called from idt.asm) ───────────────── */
void isr_handler(registers_t* regs) {
    vga_puts_color("\n\n  *** KERNEL EXCEPTION ***\n", VGA_LRED);
    vga_puts("  Exception: ");

    if (regs->int_num < 21) {
        vga_puts(exception_names[regs->int_num]);
    } else {
        vga_puts("Unknown");
    }

    vga_puts(" (#");
    vga_put_int(regs->int_num);
    vga_puts(")\n");

    if (regs->err_code) {
        vga_puts("  Error Code: ");
        vga_put_hex(regs->err_code);
        vga_putchar('\n');
    }

    vga_puts("  EIP: "); vga_put_hex(regs->eip);
    vga_puts("  CS: ");  vga_put_hex(regs->cs);
    vga_puts("  EFLAGS: "); vga_put_hex(regs->eflags);
    vga_puts("\n  EAX: "); vga_put_hex(regs->eax);
    vga_puts("  EBX: "); vga_put_hex(regs->ebx);
    vga_puts("  ECX: "); vga_put_hex(regs->ecx);
    vga_puts("  EDX: "); vga_put_hex(regs->edx);
    vga_puts_color("\n\n  System Halted.\n", VGA_LRED);

    /* Halt — unrecoverable exception */
    __asm__ volatile ("cli; hlt");
}

/* ── IRQ handler dispatch table ───────────────────────────── */
static irq_handler_t irq_handlers[16] = {0};

void irq_register_handler(uint8_t irq, irq_handler_t handler) {
    if (irq < 16) irq_handlers[irq] = handler;
}

/* Called from idt.asm for all IRQ interrupts */
void irq_handler(registers_t* regs) {
    uint8_t irq = regs->int_num - 32;  /* Convert INT number to IRQ number */

    /* Call the registered handler if one exists */
    if (irq_handlers[irq]) {
        irq_handlers[irq](regs);
    }

    /* Send End Of Interrupt (EOI) to the PIC.
     * This is MANDATORY — without it, the PIC won't send more IRQs! */
    pic_send_eoi(irq);
}
