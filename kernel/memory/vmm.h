#ifndef VMM_H
#define VMM_H
#include "../kernel.h"
#include "pmm.h"

/* Page flags */
#define PAGE_PRESENT  0x01
#define PAGE_WRITE    0x02
#define PAGE_USER     0x04

void      vmm_init(void);
void      vmm_map_page(uint32_t* page_dir, uint32_t virt, uint32_t phys, uint32_t flags);
void      vmm_unmap_page(uint32_t* page_dir, uint32_t virt);
uint32_t* vmm_get_kernel_dir(void);
uint32_t* vmm_create_address_space(void);
void      vmm_switch_page_dir(uint32_t* dir);

#endif
