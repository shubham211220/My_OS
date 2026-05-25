/*
 * MyOS — PIT (Programmable Interval Timer) Driver
 * File: kernel/drivers/timer.c
 *
 * The 8253/8254 PIT chip generates periodic timer interrupts (IRQ0).
 * It has an internal oscillator running at 1,193,182 Hz (~1.19 MHz).
 * We program a divisor to get our desired interrupt frequency.
 *
 *   interrupt_frequency = 1,193,182 / divisor
 *
 * Example: frequency = 100 Hz (100 ticks/second)
 *   divisor = 1,193,182 / 100 = 11,931
 *
 * PIT I/O Ports:
 *   0x40 = Channel 0 data (we use this — connected to IRQ0)
 *   0x41 = Channel 1 data
 *   0x42 = Channel 2 data (connected to PC speaker)
 *   0x43 = Mode/Command register
 */

#include "timer.h"
#include "pic.h"
#include "../kernel.h"
#include "../idt/idt.h"

/* Forward declaration — avoid circular include */
extern void scheduler_tick(void);

#define PIT_CHANNEL0  0x40
#define PIT_COMMAND   0x43
#define PIT_BASE_FREQ 1193182

static volatile uint32_t ticks = 0;

static void timer_callback(registers_t* regs) {
    (void)regs;
    ticks++;
    scheduler_tick();   /* Preemptive scheduling happens here every 1ms */
}

/* ── timer_init: Start the PIT at given frequency ──────────── */
void timer_init(uint32_t frequency) {
    /* Calculate the divisor */
    uint32_t divisor = PIT_BASE_FREQ / frequency;

    /*
     * Command byte for PIT: 0x36
     *   Bits 7-6: 00 = Channel 0
     *   Bits 5-4: 11 = Access: low byte then high byte
     *   Bits 3-1: 011 = Mode 3: Square Wave Generator
     *   Bit 0:    0 = 16-bit binary (not BCD)
     */
    outb(PIT_COMMAND, 0x36);

    /* Send divisor low byte then high byte */
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFF));

    /* Register our handler for IRQ0 (timer) */
    irq_register_handler(0, timer_callback);

    /* Unmask IRQ0 so the PIC lets timer interrupts through */
    pic_clear_mask(0);
}

/* ── timer_get_ticks: Return tick count since boot ──────────── */
uint32_t timer_get_ticks(void) {
    return ticks;
}

/* ── timer_sleep: Busy-wait for given milliseconds ──────────── */
void timer_sleep(uint32_t ms) {
    /*
     * This is a BUSY WAIT (polling) — the CPU does nothing useful.
     * In Phase 6 (scheduling), we'll replace this with a proper
     * sleep that lets other tasks run while waiting.
     */
    uint32_t start = ticks;
    uint32_t target = start + ms;  /* Assumes timer frequency = 1000 Hz */

    while (ticks < target) {
        /* Halt briefly — don't burn CPU completely */
        __asm__ volatile ("hlt");
    }
}
