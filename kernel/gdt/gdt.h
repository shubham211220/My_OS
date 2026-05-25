#ifndef GDT_H
#define GDT_H
#include "../kernel.h"
void gdt_init(void);
/* Segment selectors — used when setting up IDT and TSS */
#define GDT_KERNEL_CODE  0x08
#define GDT_KERNEL_DATA  0x10
#define GDT_USER_CODE    0x18
#define GDT_USER_DATA    0x20
#endif
