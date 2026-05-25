#ifndef EXEC_H
#define EXEC_H
#include "../kernel.h"

bool    do_exec(const char* path);
int32_t sys_exec_handler(const char* path);

#endif
