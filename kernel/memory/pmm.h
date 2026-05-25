#ifndef PMM_H
#define PMM_H
#include "../kernel.h"

#define PAGE_SIZE 4096

void     pmm_init(uint32_t mem_start, uint32_t mem_end);
uint32_t pmm_alloc_page(void);
void     pmm_free_page(uint32_t addr);
uint32_t pmm_alloc_pages(uint32_t count);
void     pmm_free_pages(uint32_t addr, uint32_t count);
uint32_t pmm_get_free_pages(void);
uint32_t pmm_get_total_pages(void);

#endif
