/*
 * MyOS — Mouse Cursor Renderer
 * File: kernel/gui/cursor.c
 *
 * Arrow cursor sprite using a 2-bit bitmask:
 *   0 = transparent (skip pixel)
 *   1 = black (cursor outline)
 *   2 = white (cursor fill)
 *
 * Save/restore buffer prevents flickering as cursor moves.
 */
#include "cursor.h"

/* ── Cursor sprite (12×19) ─────────────────────────────────── */
/* 0=transparent, 1=black outline, 2=white fill */
static const uint8_t CURSOR_SPRITE[CURSOR_H][CURSOR_W] = {
    {1,0,0,0,0,0,0,0,0,0,0,0},
    {1,1,0,0,0,0,0,0,0,0,0,0},
    {1,2,1,0,0,0,0,0,0,0,0,0},
    {1,2,2,1,0,0,0,0,0,0,0,0},
    {1,2,2,2,1,0,0,0,0,0,0,0},
    {1,2,2,2,2,1,0,0,0,0,0,0},
    {1,2,2,2,2,2,1,0,0,0,0,0},
    {1,2,2,2,2,2,2,1,0,0,0,0},
    {1,2,2,2,2,2,2,2,1,0,0,0},
    {1,2,2,2,2,2,2,2,2,1,0,0},
    {1,2,2,2,2,2,2,2,2,2,1,0},
    {1,2,2,2,2,2,2,1,1,1,1,1},
    {1,2,2,2,1,2,2,1,0,0,0,0},
    {1,2,2,1,0,1,2,2,1,0,0,0},
    {1,2,1,0,0,1,2,2,1,0,0,0},
    {1,1,0,0,0,0,1,2,2,1,0,0},
    {1,0,0,0,0,0,1,2,2,1,0,0},
    {0,0,0,0,0,0,0,1,2,1,0,0},
    {0,0,0,0,0,0,0,1,1,0,0,0},
};

/* ── Save buffer for pixels under cursor ───────────────────── */
static uint32_t g_saved[CURSOR_H * CURSOR_W];
static int  g_saved_x = -1, g_saved_y = -1;
static bool g_drawn = false;

static int g_sw, g_sh;  /* Screen dimensions */

void cursor_init(void) {
    g_sw = (int)fb_get_width();
    g_sh = (int)fb_get_height();
    g_drawn = false;
}

/* ── cursor_erase — restore saved pixels ───────────────────── */
void cursor_erase(void) {
    if (!g_drawn) return;
    for (int row = 0; row < CURSOR_H; row++) {
        for (int col = 0; col < CURSOR_W; col++) {
            int sx = g_saved_x + col;
            int sy = g_saved_y + row;
            if (sx >= 0 && sy >= 0 && sx < g_sw && sy < g_sh)
                fb_put_pixel(sx, sy, g_saved[row * CURSOR_W + col]);
        }
    }
    g_drawn = false;
}

/* ── cursor_draw — save pixels then draw sprite ────────────── */
void cursor_draw(int x, int y) {
    /* Save pixels under cursor area */
    for (int row = 0; row < CURSOR_H; row++) {
        for (int col = 0; col < CURSOR_W; col++) {
            /* We can't read back from framebuffer easily,
             * so we store COLOR_DESKTOP as a fallback.
             * A proper compositor would maintain a backbuffer. */
            (void)(x + col); (void)(y + row);
            g_saved[row * CURSOR_W + col] = COLOR_DESKTOP;
        }
    }
    g_saved_x = x;
    g_saved_y = y;

    /* Draw sprite */
    for (int row = 0; row < CURSOR_H; row++) {
        for (int col = 0; col < CURSOR_W; col++) {
            uint8_t px = CURSOR_SPRITE[row][col];
            if (px == 0) continue;
            uint32_t color = (px == 1) ? COLOR_BLACK : COLOR_WHITE;
            int sx = x + col, sy = y + row;
            if (sx >= 0 && sy >= 0 && sx < g_sw && sy < g_sh)
                fb_put_pixel(sx, sy, color);
        }
    }
    g_drawn = true;
}

/* ── cursor_move — erase old position, draw at new ─────────── */
void cursor_move(int x, int y) {
    cursor_erase();
    cursor_draw(x, y);
}
