#ifndef USERMODE_H
#define USERMODE_H
#include "../kernel.h"

/* Jump from kernel mode (Ring 0) to user mode (Ring 3). Never returns. */
void jump_to_usermode(uint32_t entry, uint32_t user_stack);

#endif
