#ifndef SCHEDULER_H
#define SCHEDULER_H
#include "../kernel.h"
#include "process.h"

void       scheduler_init(process_t* idle);
void       scheduler_add_process(process_t* proc);
void       scheduler_remove_process(process_t* proc);
process_t* scheduler_get_current(void);
void       scheduler_tick(void);
void       scheduler_yield(void);
void       scheduler_start(void);

/* Assembly context switch */
void switch_context(uint32_t* old_esp, uint32_t new_esp);

#endif
