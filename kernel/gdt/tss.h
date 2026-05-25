#ifndef TSS_H
#define TSS_H
#include "../kernel.h"

void tss_init(uint32_t kernel_stack);
void tss_set_kernel_stack(uint32_t stack_top);

#endif
