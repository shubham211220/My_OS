/*
 * MyOS — Mouse Cursor Renderer
 * File: kernel/gui/cursor.h / cursor.c
 *
 * Draws a hardware-style arrow cursor using a bitmask sprite.
 * Uses a save/restore mechanism to avoid corrupting the screen
 * behind the cursor as it moves.
 */
#ifndef MYOS_CURSOR_H
#define MYOS_CURSOR_H

#include "../kernel.h"
#include "framebuffer.h"

#define CURSOR_W  12
#define CURSOR_H  19

void cursor_init(void);
void cursor_draw(int x, int y);
void cursor_erase(void);   /* Restore pixels under cursor */
void cursor_move(int x, int y);

#endif /* MYOS_CURSOR_H */
