/*
 * MyOS — Window Manager
 * File: kernel/gui/wm.h
 */
#ifndef WM_H
#define WM_H

#include "../kernel.h"
#include "framebuffer.h"
#include "font.h"

#define WM_MAX_WINDOWS  8
#define WM_TITLEBAR_H   24
#define WM_BORDER       2

typedef struct {
    int      x, y, w, h;
    char     title[64];
    bool     visible;
    bool     focused;
    /* Back-buffer: pixels drawn inside the window */
    uint32_t* backbuf;  /* NULL = no backbuf, draw direct */
    /* Terminal state */
    int      term_col, term_row;   /* cursor in char cells */
    int      term_cols, term_rows; /* size in char cells   */
} window_t;

/* Init the window manager (call after fb_init) */
void wm_init(void);

/* Create a window; returns ID or -1 */
int  wm_create(int x, int y, int w, int h, const char* title);

/* Destroy window */
void wm_destroy(int id);

/* Get window pointer */
window_t* wm_get(int id);

/* Redraw one window's chrome (titlebar + border) */
void wm_draw_chrome(int id);

/* Redraw everything (desktop + all windows) */
void wm_redraw_all(void);

/* Draw desktop background with taskbar */
void wm_draw_desktop(void);

/* Print text into a window (terminal emulator) */
void wm_term_print(int id, const char* s, uint32_t color);
void wm_term_putchar(int id, char c, uint32_t color);
void wm_term_clear(int id);

/* Focus a window */
void wm_focus(int id);

/* Move a window */
void wm_move(int id, int x, int y);

#endif
