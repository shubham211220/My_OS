/*
 * MyOS — PIC (Programmable Interrupt Controller)
 * File: kernel/drivers/pic.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS THE PIC?
 *
 * The 8259A PIC is a chip that manages hardware interrupts.
 * Without it, devices (keyboard, timer, disk) couldn't signal
 * the CPU that they need attention.
 *
 * There are TWO PIC chips: Master (PIC1) and Slave (PIC2).
 * They're connected in CASCADE — slave output → master input.
 *
 *   Master PIC (PIC1):           Slave PIC (PIC2):
 *     IRQ0  → Timer               IRQ8  → CMOS RTC
 *     IRQ1  → Keyboard            IRQ9  → Free
 *     IRQ2  → Slave PIC cascade   IRQ10 → Free
 *     IRQ3  → COM2                IRQ11 → Free
 *     IRQ4  → COM1                IRQ12 → PS/2 Mouse
 *     IRQ5  → LPT2                IRQ13 → FPU
 *     IRQ6  → Floppy              IRQ14 → ATA Primary
 *     IRQ7  → LPT1                IRQ15 → ATA Secondary
 *
 * THE REMAPPING PROBLEM:
 *   By default, the PIC sends:
 *     IRQ0-7  → INT 8-15
 *     IRQ8-15 → INT 70h-77h
 *
 *   But INT 8-15 are used by the CPU for EXCEPTIONS!
 *   (INT 8 = Double Fault, INT 13 = GPF, INT 14 = Page Fault)
 *
 *   This causes CONFLICTS. The fix: REMAP the PIC so that:
 *     IRQ0-7  → INT 32-39  (after all CPU exceptions)
 *     IRQ8-15 → INT 40-47
 *
 * PIC I/O PORTS:
 *   Master: Command = 0x20, Data = 0x21
 *   Slave:  Command = 0xA0, Data = 0xA1
 *
 * END OF INTERRUPT (EOI):
 *   After handling an IRQ, you MUST send EOI (0x20) to the PIC.
 *   Without it, the PIC thinks you're still handling the interrupt
 *   and won't send any more IRQs — keyboard/timer stops working!
 * ═══════════════════════════════════════════════════════════
 */

#include "pic.h"
#include "../kernel.h"

/* ── PIC Port Addresses ────────────────────────────────────── */
#define PIC1_CMD    0x20    /* Master PIC command port  */
#define PIC1_DATA   0x21    /* Master PIC data port     */
#define PIC2_CMD    0xA0    /* Slave PIC command port   */
#define PIC2_DATA   0xA1    /* Slave PIC data port      */

/* ── PIC Commands ──────────────────────────────────────────── */
#define PIC_EOI     0x20    /* End Of Interrupt command */

/* Initialization Control Words (ICWs) */
/* ICW1: Start initialization sequence */
#define ICW1_INIT   0x10    /* Must have this bit set    */
#define ICW1_ICW4   0x01    /* ICW4 will be sent         */
/* ICW4: Additional mode info */
#define ICW4_8086   0x01    /* 8086/88 mode (not MCS-80) */

/* ── PIC IRQ offset after remapping ───────────────────────── */
#define PIC1_OFFSET  32     /* IRQ 0-7  → INT 32-39 */
#define PIC2_OFFSET  40     /* IRQ 8-15 → INT 40-47 */

/* ── pic_init: Remap and initialize both PICs ──────────────── */
void pic_init(void) {
    /*
     * The PIC initialization sequence (4 Control Words):
     * ICW1 → ICW2 → ICW3 → ICW4
     *
     * We send these in order by writing to the command/data ports.
     * io_wait() adds a short delay because old hardware can be slow.
     */

    /* Save current interrupt masks (we'll restore them later) */
    uint8_t mask1 = inb(PIC1_DATA);
    uint8_t mask2 = inb(PIC2_DATA);

    /* ── ICW1: Start initialization ────────────────────────── */
    /* Tell both PICs: "begin 4-step init, ICW4 will follow"   */
    outb(PIC1_CMD,  ICW1_INIT | ICW1_ICW4);
    io_wait();
    outb(PIC2_CMD,  ICW1_INIT | ICW1_ICW4);
    io_wait();

    /* ── ICW2: Set interrupt vector offsets ────────────────── */
    /* Master PIC: map IRQ0-7 to INT 32-39                      */
    outb(PIC1_DATA, PIC1_OFFSET);
    io_wait();
    /* Slave PIC: map IRQ8-15 to INT 40-47                      */
    outb(PIC2_DATA, PIC2_OFFSET);
    io_wait();

    /* ── ICW3: Cascade configuration ───────────────────────── */
    /* Master: slave is connected at IRQ2 (bit 2 = 0b00000100)  */
    outb(PIC1_DATA, 0x04);
    io_wait();
    /* Slave: its cascade identity is 2                          */
    outb(PIC2_DATA, 0x02);
    io_wait();

    /* ── ICW4: Set 8086 mode ────────────────────────────────── */
    outb(PIC1_DATA, ICW4_8086);
    io_wait();
    outb(PIC2_DATA, ICW4_8086);
    io_wait();

    /* Restore the saved masks */
    outb(PIC1_DATA, mask1);
    outb(PIC2_DATA, mask2);

    /* Mask (disable) all IRQs initially.
     * Individual drivers will unmask their IRQ when they init. */
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

/* ── pic_send_eoi: Signal end of interrupt ─────────────────── */
/*
 * MUST be called at the end of every IRQ handler.
 * For IRQ 8-15 (slave PIC), we must send EOI to BOTH PICs.
 */
void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        /* Slave PIC needs EOI for IRQs 8-15 */
        outb(PIC2_CMD, PIC_EOI);
    }
    /* Master PIC always needs EOI */
    outb(PIC1_CMD, PIC_EOI);
}

/* ── pic_set_mask: Disable a specific IRQ ──────────────────── */
void pic_set_mask(uint8_t irq) {
    uint16_t port;
    uint8_t  value;

    if (irq < 8) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq -= 8;
    }
    value = inb(port) | (1 << irq);  /* Set bit = mask (disable) */
    outb(port, value);
}

/* ── pic_clear_mask: Enable a specific IRQ ─────────────────── */
void pic_clear_mask(uint8_t irq) {
    uint16_t port;
    uint8_t  value;

    if (irq < 8) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq -= 8;
    }
    value = inb(port) & ~(1 << irq);  /* Clear bit = unmask (enable) */
    outb(port, value);
}
