/*
 * MyOS — Kernel Header
 * File: kernel/kernel.h
 *
 * Shared types and declarations used across all kernel files.
 */

#ifndef KERNEL_H
#define KERNEL_H

/* ── Fixed-width integer types ─────────────────────────────── */
typedef unsigned char      uint8_t;
typedef unsigned short     uint16_t;
typedef unsigned int       uint32_t;
typedef unsigned long long uint64_t;
typedef signed char        int8_t;
typedef signed short       int16_t;
typedef signed int         int32_t;
typedef signed long long   int64_t;
typedef unsigned int       size_t;
typedef unsigned int       uintptr_t;

/* bool — guard against C23 where 'bool' is a built-in keyword */
#ifndef __cplusplus
#if !defined(__bool_true_false_are_defined)
typedef unsigned char bool;
#define true  1
#define false 0
#define __bool_true_false_are_defined 1
#endif
#endif
#define NULL  ((void*)0)

/* ── Port I/O inline functions ─────────────────────────────── */
/*
 * x86 has two address spaces:
 *   1. Memory (accessed with mov)
 *   2. I/O ports (accessed with in/out instructions)
 *
 * Hardware devices (keyboard, PIC, PIT, serial) are controlled
 * by reading/writing to specific I/O port numbers.
 *
 * 'outb' writes a byte to a port.
 * 'inb'  reads a byte from a port.
 *
 * '__attribute__((always_inline))' and 'static inline' tell GCC
 * to paste the asm directly at each call site (no function call overhead).
 */

static inline void outb(uint16_t port, uint8_t value) {
    /*
     * "out dx, al" — write AL to the port number in DX
     * Constraints:
     *   "d" (port)  → port number goes into DX register
     *   "a" (value) → value goes into AL (low byte of AX)
     */
    __asm__ volatile ("outb %1, %0" : : "dN"(port), "a"(value));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t result;
    /*
     * "in al, dx" — read from port in DX into AL
     * "=a" (result) → output: put AL into 'result'
     * "dN" (port)   → input: port number in DX
     */
    __asm__ volatile ("inb %1, %0" : "=a"(result) : "dN"(port));
    return result;
}

static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %1, %0" : : "dN"(port), "a"(value));
}

static inline uint16_t inw(uint16_t port) {
    uint16_t result;
    __asm__ volatile ("inw %1, %0" : "=a"(result) : "dN"(port));
    return result;
}

/* Small I/O delay — needed after some port writes (hardware settling time) */
static inline void io_wait(void) {
    outb(0x80, 0x00);   /* Port 0x80 is unused — writing here just wastes time */
}

/* ── VGA prototypes (from kernel.c) ────────────────────────── */
void vga_clear(void);
void vga_set_color(uint8_t color);
void vga_putchar(char c);
void vga_puts(const char* str);
void vga_puts_color(const char* str, uint8_t color);
void vga_put_hex(uint32_t value);
void vga_put_int(int value);

/* VGA color constants */
#define VGA_BLACK   0x00
#define VGA_BLUE    0x01
#define VGA_GREEN   0x02
#define VGA_CYAN    0x03
#define VGA_RED     0x04
#define VGA_WHITE   0x0F
#define VGA_YELLOW  0x0E
#define VGA_LGREEN  0x0A
#define VGA_LCYAN   0x0B
#define VGA_LRED    0x0C

/* ── GDT prototypes ────────────────────────────────────────── */
void gdt_init(void);

/* ── IDT prototypes ────────────────────────────────────────── */
void idt_init(void);

/* ── PIC prototypes ────────────────────────────────────────── */
void pic_init(void);
void pic_send_eoi(uint8_t irq);

/* ── Keyboard prototypes ───────────────────────────────────── */
void keyboard_init(void);
char keyboard_getchar(void);

/* ── Timer prototypes ──────────────────────────────────────── */
void timer_init(uint32_t frequency);
uint32_t timer_get_ticks(void);
void timer_sleep(uint32_t ms);

#endif /* KERNEL_H */
