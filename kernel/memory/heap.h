#ifndef HEAP_H
#define HEAP_H
#include "../kernel.h"

void  heap_init(void);
void* kmalloc(uint32_t size);
void  kfree(void* ptr);
void* kcalloc(uint32_t count, uint32_t size);
void* krealloc(void* ptr, uint32_t new_size);
void  heap_dump(void);

#endif
