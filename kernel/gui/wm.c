/*
 * MyOS — Window Manager Implementation
 * File: kernel/gui/wm.c
 *
 * Manages up to 8 windows with title bars, borders, and
 * a built-in terminal emulator per window.
 */
#include "wm.h"
#include "../memory/heap.h"

/* ── Private state ─────────────────────────────────────────── */
static window_t g_windows[WM_MAX_WINDOWS];
static int      g_focused = -1;
static uint32_t g_scr_w, g_scr_h;

/* ── String helpers (no libc) ──────────────────────────────── */
static void _strcpy(char* d, const char* s) {
    while (*s) { *d++ = *s++; } *d = 0;
}
static void _memset32(uint32_t* p, uint32_t v, int n) {
    for (int i = 0; i < n; i++) p[i] = v;
}

/* ─────────────────────────────────────────────────────────────
 * wm_init
 * ──────────────────────────────────────────────────────────── */
void wm_init(void) {
    g_scr_w = fb_get_width();
    g_scr_h = fb_get_height();
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        g_windows[i].visible = false;
    wm_draw_desktop();
}

/* ─────────────────────────────────────────────────────────────
 * wm_draw_desktop — gradient background + taskbar
 * ──────────────────────────────────────────────────────────── */
void wm_draw_desktop(void) {
    /* Gradient sky */
    fb_fill_gradient(0, 0, (int)g_scr_w, (int)g_scr_h - 32,
                     COLOR_DESKTOP, RGB(0x10, 0x10, 0x20));

    /* Stars (pseudo-random dots) */
    for (int i = 0; i < 200; i++) {
        int sx = (i * 137 + i * i * 31) % (int)g_scr_w;
        int sy = (i * 97  + i * 53)     % ((int)g_scr_h - 50);
        uint8_t br = 100 + (i * 73) % 155;
        fb_put_pixel(sx, sy, RGB(br, br, br));
    }

    /* Taskbar at bottom */
    int tb_y = (int)g_scr_h - 32;
    fb_fill_gradient(0, tb_y, (int)g_scr_w, 32,
                     RGB(0x28, 0x28, 0x3C), RGB(0x18, 0x18, 0x28));
    fb_draw_line(0, tb_y, (int)g_scr_w, tb_y, COLOR_ACCENT);

    /* OS label in taskbar */
    font_draw_str_trans(10, tb_y + 8, "MyOS v0.10", COLOR_ACCENT);

    /* Clock placeholder */
    font_draw_str_trans((int)g_scr_w - 90, tb_y + 8,
                        "GUI Mode", COLOR_TEXT_DIM);
}

/* ─────────────────────────────────────────────────────────────
 * wm_create
 * ──────────────────────────────────────────────────────────── */
int wm_create(int x, int y, int w, int h, const char* title) {
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (!g_windows[i].visible) {
            window_t* win = &g_windows[i];
            win->x = x; win->y = y;
            win->w = w; win->h = h;
            win->visible = true;
            win->focused = false;
            _strcpy(win->title, title);
            win->term_cols = (w - WM_BORDER*2) / FONT_W;
            win->term_rows = (h - WM_TITLEBAR_H - WM_BORDER) / FONT_H;
            win->term_col  = 0;
            win->term_row  = 0;
            win->backbuf   = (uint32_t*)kmalloc(
                (uint32_t)(w * (h - WM_TITLEBAR_H)) * 4);
            if (win->backbuf)
                _memset32(win->backbuf, COLOR_WINBG,
                          w * (h - WM_TITLEBAR_H));
            wm_focus(i);
            wm_draw_chrome(i);
            return i;
        }
    }
    return -1;
}

/* ─────────────────────────────────────────────────────────────
 * wm_destroy
 * ──────────────────────────────────────────────────────────── */
void wm_destroy(int id) {
    if (id < 0 || id >= WM_MAX_WINDOWS) return;
    if (g_windows[id].backbuf)
        kfree(g_windows[id].backbuf);
    g_windows[id].visible = false;
    if (g_focused == id) g_focused = -1;
}

window_t* wm_get(int id) {
    if (id < 0 || id >= WM_MAX_WINDOWS) return NULL;
    return g_windows[id].visible ? &g_windows[id] : NULL;
}

/* ─────────────────────────────────────────────────────────────
 * wm_focus
 * ──────────────────────────────────────────────────────────── */
void wm_focus(int id) {
    if (g_focused >= 0 && g_focused < WM_MAX_WINDOWS)
        g_windows[g_focused].focused = false;
    g_focused = id;
    if (id >= 0) g_windows[id].focused = true;
}

/* ─────────────────────────────────────────────────────────────
 * wm_draw_chrome — draw title bar + border for one window
 * ──────────────────────────────────────────────────────────── */
void wm_draw_chrome(int id) {
    if (id < 0 || id >= WM_MAX_WINDOWS) return;
    window_t* win = &g_windows[id];
    if (!win->visible) return;

    int x = win->x, y = win->y, w = win->w;
    bool foc = win->focused;

    /* Outer border */
    fb_draw_rect(x - WM_BORDER, y - WM_TITLEBAR_H - WM_BORDER,
                 w + WM_BORDER*2,
                 win->h + WM_TITLEBAR_H + WM_BORDER*2,
                 foc ? COLOR_ACCENT : COLOR_WINBORDER);

    /* Title bar gradient */
    fb_fill_gradient(x, y - WM_TITLEBAR_H, w, WM_TITLEBAR_H,
                     foc ? COLOR_TITLEBARF : COLOR_TITLEBAR,
                     foc ? RGB(0x33, 0x33, 0x55) : RGB(0x20, 0x20, 0x30));

    /* Title text centered */
    font_draw_centered(x, y - WM_TITLEBAR_H, w, WM_TITLEBAR_H,
                       win->title, COLOR_TEXT);

    /* Window control buttons */
    int btn_y = y - WM_TITLEBAR_H + 5;
    /* Close button (red) */
    fb_fill_circle(x + w - 12, btn_y + 7, 6, COLOR_CLOSE_BTN);
    /* Minimize (yellow) */
    fb_fill_circle(x + w - 28, btn_y + 7, 6, COLOR_MIN_BTN);
    /* Maximize (green) */
    fb_fill_circle(x + w - 44, btn_y + 7, 6, COLOR_MAX_BTN);

    /* Window interior fill */
    fb_fill_rect(x, y, w, win->h, COLOR_WINBG);

    /* Accent line under title bar */
    fb_draw_line(x, y, x + w, y,
                 foc ? COLOR_ACCENT : COLOR_WINBORDER);

    /* Redraw backbuf if present */
    if (win->backbuf) {
        fb_blit(x, y, w, win->h, win->backbuf, w);
    }
}

/* ─────────────────────────────────────────────────────────────
 * wm_redraw_all
 * ──────────────────────────────────────────────────────────── */
void wm_redraw_all(void) {
    wm_draw_desktop();
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_windows[i].visible)
            wm_draw_chrome(i);
}

/* ─────────────────────────────────────────────────────────────
 * wm_move
 * ──────────────────────────────────────────────────────────── */
void wm_move(int id, int x, int y) {
    if (id < 0 || id >= WM_MAX_WINDOWS) return;
    g_windows[id].x = x;
    g_windows[id].y = y;
}

/* ─────────────────────────────────────────────────────────────
 * Terminal emulator — draw text inside a window
 *
 * Each window acts as an independent text terminal.
 * Characters are written into the backbuffer and blitted.
 * ──────────────────────────────────────────────────────────── */

/* Blit one character cell to the backbuffer */
static void _term_blit_char(window_t* win, int col, int row,
                             char c, uint32_t fg)
{
    if (!win->backbuf) return;
    int px = col * FONT_W;
    int py = row * FONT_H;
    if (px + FONT_W > win->w || py + FONT_H > win->h) return;

    const uint8_t* glyph = &g_font8x16[(unsigned char)c * FONT_H];
    for (int r = 0; r < FONT_H; r++) {
        uint8_t bits = glyph[r];
        for (int cx = 0; cx < FONT_W; cx++) {
            uint32_t color = (bits & (0x80 >> cx)) ? fg : COLOR_WINBG;
            win->backbuf[(py + r) * win->w + px + cx] = color;
        }
    }
}

/* Scroll the terminal content up by one row */
static void _term_scroll(window_t* win) {
    if (!win->backbuf) return;
    int row_pixels = FONT_H * win->w;
    int total      = win->h * win->w;
    int shift      = row_pixels;
    /* Move everything up by one row */
    for (int i = 0; i < total - shift; i++)
        win->backbuf[i] = win->backbuf[i + shift];
    /* Clear the last row */
    _memset32(win->backbuf + total - row_pixels, COLOR_WINBG, row_pixels);
    win->term_row--;
}

void wm_term_putchar(int id, char c, uint32_t color) {
    window_t* win = wm_get(id);
    if (!win) return;

    if (c == '\n') {
        win->term_col = 0;
        win->term_row++;
    } else if (c == '\r') {
        win->term_col = 0;
    } else if (c == '\b') {
        if (win->term_col > 0) {
            win->term_col--;
            _term_blit_char(win, win->term_col, win->term_row, ' ', color);
        }
    } else {
        _term_blit_char(win, win->term_col, win->term_row, c, color);
        win->term_col++;
        if (win->term_col >= win->term_cols) {
            win->term_col = 0;
            win->term_row++;
        }
    }

    if (win->term_row >= win->term_rows) _term_scroll(win);

    /* Blit backbuf to screen */
    if (win->backbuf)
        fb_blit(win->x, win->y, win->w, win->h, win->backbuf, win->w);
}

void wm_term_print(int id, const char* s, uint32_t color) {
    while (*s) wm_term_putchar(id, *s++, color);
}

void wm_term_clear(int id) {
    window_t* win = wm_get(id);
    if (!win) return;
    if (win->backbuf)
        _memset32(win->backbuf, COLOR_WINBG, win->w * win->h);
    win->term_col = win->term_row = 0;
    if (win->backbuf)
        fb_blit(win->x, win->y, win->w, win->h, win->backbuf, win->w);
}
