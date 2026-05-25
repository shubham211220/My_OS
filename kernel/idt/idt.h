#ifndef IDT_H
#define IDT_H
#include "../kernel.h"

void idt_init(void);

/* Register a handler for a hardware IRQ (0-15) */
typedef struct {
    uint32_t ds;
    uint32_t edi, esi, ebp, esp;
    uint32_t ebx, edx, ecx, eax;
    uint32_t int_num, err_code;
    uint32_t eip, cs, eflags;
    uint32_t useresp, ss;
} registers_t;

typedef void (*irq_handler_t)(registers_t*);
void irq_register_handler(uint8_t irq, irq_handler_t handler);

/* Register a user-callable INT gate (DPL=3) — used by syscall_init */
void idt_register_syscall(uint8_t num, uint32_t handler);

/* Declared here so idt.c can call pic_send_eoi */
void pic_send_eoi(uint8_t irq);

#endif
