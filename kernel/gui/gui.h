/*
 * MyOS — GUI Event Loop & Window Drag
 * File: kernel/gui/gui.h
 *
 * Ties together mouse, cursor, and window manager into a
 * unified event processing loop.
 */
#ifndef GUI_H
#define GUI_H

#include "../kernel.h"
#include "framebuffer.h"
#include "wm.h"
#include "cursor.h"
#include "../drivers/mouse.h"

/* GUI event types */
typedef enum {
    GUI_EVENT_NONE        = 0,
    GUI_EVENT_MOUSE_MOVE  = 1,
    GUI_EVENT_LEFT_DOWN   = 2,
    GUI_EVENT_LEFT_UP     = 3,
    GUI_EVENT_KEY         = 4,
} gui_event_type_t;

typedef struct {
    gui_event_type_t type;
    int  x, y;         /* Mouse position */
    int  dx, dy;       /* Mouse delta    */
    char key;          /* Key (for KEY events) */
    int  window_id;    /* Which window was hit (-1 = none) */
} gui_event_t;

/* Initialize GUI event loop (call after wm_init + mouse_init) */
void gui_init(void);

/* Poll for the next event (non-blocking, returns false if none) */
bool gui_poll(gui_event_t* ev);

/* Process one event: handles window dragging, close button, focus */
void gui_handle_event(const gui_event_t* ev);

/* Full GUI tick: call this from the main loop */
void gui_tick(void);

/* Hit test: which window (if any) is the mouse over?
 * Returns window ID, or -1. Sets *in_titlebar = true
 * if hovering over the title bar. */
int gui_hittest(int x, int y, bool* in_titlebar);

/* Draw a GUI button; returns true if currently hovered */
bool gui_button(int x, int y, int w, int h,
                const char* label, uint32_t bg, uint32_t fg);

#endif
