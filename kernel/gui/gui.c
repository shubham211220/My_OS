/*
 * MyOS — GUI Event Loop & Window Drag Implementation
 * File: kernel/gui/gui.c
 */
#include "gui.h"
#include "font.h"
#include "../drivers/keyboard.h"

/* ── Drag state ────────────────────────────────────────────── */
static bool g_dragging   = false;
static int  g_drag_win   = -1;
static int  g_drag_off_x = 0;   /* Mouse offset from window origin */
static int  g_drag_off_y = 0;

/* ── Previous mouse state for delta ────────────────────────── */
static int g_prev_x = -1, g_prev_y = -1;

/* ─────────────────────────────────────────────────────────────
 * gui_init
 * ──────────────────────────────────────────────────────────── */
void gui_init(void) {
    cursor_init();
    const mouse_state_t* m = mouse_get_state();
    g_prev_x = m->x;
    g_prev_y = m->y;
    cursor_draw(m->x, m->y);
}

/* ─────────────────────────────────────────────────────────────
 * gui_hittest — find which window (if any) mouse is over
 * ──────────────────────────────────────────────────────────── */
int gui_hittest(int x, int y, bool* in_titlebar) {
    if (in_titlebar) *in_titlebar = false;
    /* Check windows in reverse order (topmost first) */
    for (int i = WM_MAX_WINDOWS - 1; i >= 0; i--) {
        window_t* w = wm_get(i);
        if (!w) continue;
        int wx = w->x - WM_BORDER;
        int wy = w->y - WM_TITLEBAR_H - WM_BORDER;
        int ww = w->w + WM_BORDER * 2;
        int wh = w->h + WM_TITLEBAR_H + WM_BORDER * 2;
        if (x >= wx && x < wx + ww && y >= wy && y < wy + wh) {
            if (in_titlebar)
                *in_titlebar = (y < w->y);
            return i;
        }
    }
    return -1;
}

/* ─────────────────────────────────────────────────────────────
 * gui_poll — generate events from mouse/keyboard state
 * ──────────────────────────────────────────────────────────── */
bool gui_poll(gui_event_t* ev) {
    const mouse_state_t* m = mouse_get_state();

    /* Mouse move */
    if (m->x != g_prev_x || m->y != g_prev_y) {
        ev->type = GUI_EVENT_MOUSE_MOVE;
        ev->x = m->x; ev->y = m->y;
        ev->dx = m->x - g_prev_x;
        ev->dy = m->y - g_prev_y;
        g_prev_x = m->x; g_prev_y = m->y;
        bool in_tb;
        ev->window_id = gui_hittest(m->x, m->y, &in_tb);
        return true;
    }
    /* Left click */
    if (m->left_clicked) {
        ev->type = GUI_EVENT_LEFT_DOWN;
        ev->x = m->x; ev->y = m->y;
        ev->dx = ev->dy = 0;
        bool in_tb;
        ev->window_id = gui_hittest(m->x, m->y, &in_tb);
        return true;
    }
    if (m->left_released) {
        ev->type = GUI_EVENT_LEFT_UP;
        ev->x = m->x; ev->y = m->y;
        ev->dx = ev->dy = 0;
        ev->window_id = -1;
        return true;
    }
    /* Keyboard */
    if (keyboard_haschar()) {
        ev->type = GUI_EVENT_KEY;
        ev->key  = keyboard_getchar();
        ev->x = m->x; ev->y = m->y;
        ev->window_id = -1; /* goes to focused window */
        return true;
    }
    return false;
}

/* ─────────────────────────────────────────────────────────────
 * gui_handle_event — process one event
 * ──────────────────────────────────────────────────────────── */
void gui_handle_event(const gui_event_t* ev) {
    const mouse_state_t* m = mouse_get_state();

    switch (ev->type) {

    case GUI_EVENT_MOUSE_MOVE:
        /* Update cursor */
        cursor_move(ev->x, ev->y);

        /* Drag window */
        if (g_dragging && g_drag_win >= 0) {
            window_t* w = wm_get(g_drag_win);
            if (w) {
                int nx = ev->x - g_drag_off_x;
                int ny = ev->y - g_drag_off_y;
                /* Keep title bar on screen */
                if (nx < 0) nx = 0;
                if (ny < WM_TITLEBAR_H) ny = WM_TITLEBAR_H;
                if (nx + w->w > (int)fb_get_width())
                    nx = (int)fb_get_width() - w->w;
                if (ny + w->h > (int)fb_get_height() - 32)
                    ny = (int)fb_get_height() - 32 - w->h;
                wm_move(g_drag_win, nx, ny);
                wm_redraw_all();
                cursor_draw(ev->x, ev->y);
            }
        }
        break;

    case GUI_EVENT_LEFT_DOWN: {
        bool in_titlebar = false;
        int hit = gui_hittest(ev->x, ev->y, &in_titlebar);
        if (hit >= 0) {
            wm_focus(hit);
            wm_draw_chrome(hit);
            cursor_draw(ev->x, ev->y);

            /* Start drag if clicking on title bar */
            if (in_titlebar) {
                window_t* w = wm_get(hit);
                /* Check if clicking close button (top-right area) */
                if (w && ev->x > w->x + w->w - 50 &&
                         ev->y < w->y) {
                    /* Close button — destroy window */
                    wm_destroy(hit);
                    wm_redraw_all();
                    cursor_draw(m->x, m->y);
                } else {
                    g_dragging   = true;
                    g_drag_win   = hit;
                    g_drag_off_x = ev->x - wm_get(hit)->x;
                    g_drag_off_y = ev->y - wm_get(hit)->y +
                                   WM_TITLEBAR_H;
                }
            }
        }
        break;
    }

    case GUI_EVENT_LEFT_UP:
        g_dragging = false;
        g_drag_win = -1;
        break;

    case GUI_EVENT_KEY:
        /* Key events go to focused window's terminal */
        /* (handled by caller) */
        break;

    default: break;
    }
}

/* ─────────────────────────────────────────────────────────────
 * gui_tick — call once per frame from main loop
 * ──────────────────────────────────────────────────────────── */
void gui_tick(void) {
    gui_event_t ev;
    if (gui_poll(&ev))
        gui_handle_event(&ev);
}

/* ─────────────────────────────────────────────────────────────
 * gui_button — draw a button; returns true if hovered
 * ──────────────────────────────────────────────────────────── */
bool gui_button(int x, int y, int w, int h,
                const char* label, uint32_t bg, uint32_t fg)
{
    const mouse_state_t* m = mouse_get_state();
    bool hovered = (m->x >= x && m->x < x + w &&
                    m->y >= y && m->y < y + h);

    uint32_t btn_color = hovered ? COLOR_BTNHOV : bg;
    fb_fill_rounded_rect(x, y, w, h, 4, btn_color);
    fb_draw_rect(x, y, w, h, hovered ? COLOR_ACCENT : COLOR_WINBORDER);
    font_draw_centered(x, y, w, h, label, fg);
    return hovered;
}
