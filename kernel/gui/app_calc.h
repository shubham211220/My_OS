/*
 * MyOS — Calculator App Header
 * File: kernel/gui/app_calc.h
 */
#ifndef APP_CALC_H
#define APP_CALC_H
#include "../kernel.h"
#include "../drivers/mouse.h"

void app_calc_open(void);
bool app_calc_is_open(void);
void app_calc_tick(void);   /* Call each frame to handle clicks */
#endif
