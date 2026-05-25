/*
 * MyOS — Framebuffer Driver Implementation
 * File: kernel/gui/framebuffer.c
 *
 * Provides pixel-level drawing primitives on top of the VESA VBE
 * linear framebuffer set up by the bootloader.
 *
 * ALL DRAWING IS DIRECT MEMORY WRITES — no BIOS, no GPU API.
 * We just compute the pixel address and write a 32-bit color value.
 */

#include "framebuffer.h"

/* ── Private state ──────────────────────────────────────────── */
static uint32_t* g_fb      = NULL;    /* Pointer to framebuffer   */
static uint32_t  g_width   = 0;
static uint32_t  g_height  = 0;
static uint32_t  g_pitch   = 0;       /* Bytes per row            */
static uint32_t  g_pitch4  = 0;       /* Pixels per row (pitch/4) */
static uint8_t   g_bpp     = 0;
static bool      g_active  = false;   /* VBE mode is active       */

/* ─────────────────────────────────────────────────────────────
 * fb_init — read BootInfo and set up framebuffer pointer
 *
 * Called early in kernel_main() before any drawing.
 * Returns true if a valid framebuffer was found.
 * ──────────────────────────────────────────────────────────── */
bool fb_init(void)
{
    /*
     * The bootloader wrote BootInfo at physical address 0x7000.
     * In our flat-mapped kernel, virtual == physical for low memory.
     */
    boot_info_t* bi = (boot_info_t*)BOOT_INFO_ADDR;

    if (bi->magic != BOOT_INFO_MAGIC || bi->fb_addr == 0) {
        /* VBE not available — kernel falls back to VGA text mode */
        return false;
    }

    g_fb     = (uint32_t*)(uintptr_t)bi->fb_addr;
    g_width  = bi->width;
    g_height = bi->height;
    g_pitch  = bi->pitch;      /* bytes per row  */
    g_pitch4 = g_pitch / 4;    /* uint32_t steps per row */
    g_bpp    = bi->bpp;
    g_active = true;

    return true;
}

bool     fb_available(void) { return g_active; }
uint32_t fb_get_width(void)  { return g_width; }
uint32_t fb_get_height(void) { return g_height; }

/* ─────────────────────────────────────────────────────────────
 * Inline helpers
 * ──────────────────────────────────────────────────────────── */

/* Clamp value to [lo, hi] */
static inline int clamp(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Check if point is in screen bounds */
static inline bool in_bounds(int x, int y) {
    return (x >= 0 && y >= 0 &&
            (uint32_t)x < g_width &&
            (uint32_t)y < g_height);
}

/* ─────────────────────────────────────────────────────────────
 * fb_put_pixel — draw a single pixel
 *
 * This is the most fundamental primitive. Everything else
 * is built from this.
 *
 * Address of pixel (x, y):
 *   g_fb + y * (pitch / 4) + x
 *   (pitch/4 because g_fb is uint32_t*, so each step = 4 bytes)
 * ──────────────────────────────────────────────────────────── */
void fb_put_pixel(int x, int y, uint32_t color)
{
    if (!g_active || !in_bounds(x, y)) return;
    g_fb[(uint32_t)y * g_pitch4 + (uint32_t)x] = color;
}

/* ─────────────────────────────────────────────────────────────
 * fb_fill_rect — filled axis-aligned rectangle
 *
 * Most common operation: drawing backgrounds, buttons, etc.
 * We write entire rows at once using a row pointer for speed.
 * ──────────────────────────────────────────────────────────── */
void fb_fill_rect(int x, int y, int w, int h, uint32_t color)
{
    if (!g_active) return;

    /* Clip to screen */
    int x2 = x + w;
    int y2 = y + h;
    x  = clamp(x,  0, (int)g_width);
    y  = clamp(y,  0, (int)g_height);
    x2 = clamp(x2, 0, (int)g_width);
    y2 = clamp(y2, 0, (int)g_height);
    if (x >= x2 || y >= y2) return;

    for (int row = y; row < y2; row++) {
        uint32_t* line = g_fb + (uint32_t)row * g_pitch4;
        for (int col = x; col < x2; col++) {
            line[col] = color;
        }
    }
}

/* ─────────────────────────────────────────────────────────────
 * fb_draw_rect — rectangle outline (hollow)
 * ──────────────────────────────────────────────────────────── */
void fb_draw_rect(int x, int y, int w, int h, uint32_t color)
{
    if (!g_active) return;
    fb_fill_rect(x,         y,         w, 1, color);  /* Top     */
    fb_fill_rect(x,         y + h - 1, w, 1, color);  /* Bottom  */
    fb_fill_rect(x,         y,         1, h, color);  /* Left    */
    fb_fill_rect(x + w - 1, y,         1, h, color);  /* Right   */
}

/* ─────────────────────────────────────────────────────────────
 * fb_draw_line — Bresenham's line algorithm
 *
 * Draws a line between any two points. Works for all slopes.
 * ──────────────────────────────────────────────────────────── */
void fb_draw_line(int x0, int y0, int x1, int y1, uint32_t color)
{
    if (!g_active) return;

    int dx =  (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    while (1) {
        fb_put_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* ─────────────────────────────────────────────────────────────
 * fb_fill_rounded_rect — filled rectangle with rounded corners
 *
 * Gives windows and buttons a modern look.
 * r = corner radius in pixels.
 * ──────────────────────────────────────────────────────────── */
void fb_fill_rounded_rect(int x, int y, int w, int h, int r, uint32_t color)
{
    if (!g_active) return;
    if (r <= 0 || r * 2 > w || r * 2 > h) {
        fb_fill_rect(x, y, w, h, color);
        return;
    }

    /* Fill the three non-corner regions */
    fb_fill_rect(x + r, y,     w - 2*r, h,     color); /* Center column */
    fb_fill_rect(x,     y + r, r,       h-2*r, color); /* Left strip    */
    fb_fill_rect(x+w-r, y + r, r,       h-2*r, color); /* Right strip   */

    /* Draw the 4 rounded corners using filled quarter-circles */
    /* Corner centers: (x+r, y+r), (x+w-r-1, y+r), etc. */
    int cx1 = x + r,       cy1 = y + r;
    int cx2 = x + w - r - 1, cy2 = y + r;
    int cx3 = x + r,       cy3 = y + h - r - 1;
    int cx4 = x + w - r - 1, cy4 = y + h - r - 1;

    for (int dy2 = 0; dy2 <= r; dy2++) {
        for (int dx2 = 0; dx2 <= r; dx2++) {
            if (dx2*dx2 + dy2*dy2 <= r*r) {
                fb_put_pixel(cx1 - dx2, cy1 - dy2, color);
                fb_put_pixel(cx2 + dx2, cy2 - dy2, color);
                fb_put_pixel(cx3 - dx2, cy3 + dy2, color);
                fb_put_pixel(cx4 + dx2, cy4 + dy2, color);
            }
        }
    }
}

/* ─────────────────────────────────────────────────────────────
 * fb_fill_circle / fb_draw_circle — Midpoint circle algorithm
 * ──────────────────────────────────────────────────────────── */
void fb_fill_circle(int cx, int cy, int radius, uint32_t color)
{
    if (!g_active) return;
    for (int y = -radius; y <= radius; y++) {
        for (int x = -radius; x <= radius; x++) {
            if (x*x + y*y <= radius*radius) {
                fb_put_pixel(cx + x, cy + y, color);
            }
        }
    }
}

void fb_draw_circle(int cx, int cy, int radius, uint32_t color)
{
    if (!g_active) return;
    int x = 0, y = radius, d = 3 - 2 * radius;
    while (y >= x) {
        fb_put_pixel(cx+x, cy+y, color); fb_put_pixel(cx-x, cy+y, color);
        fb_put_pixel(cx+x, cy-y, color); fb_put_pixel(cx-x, cy-y, color);
        fb_put_pixel(cx+y, cy+x, color); fb_put_pixel(cx-y, cy+x, color);
        fb_put_pixel(cx+y, cy-x, color); fb_put_pixel(cx-y, cy-x, color);
        if (d < 0) d += 4*x + 6;
        else       { d += 4*(x-y) + 10; y--; }
        x++;
    }
}

/* ─────────────────────────────────────────────────────────────
 * fb_fill_gradient — vertical linear gradient
 *
 * Interpolates between top_color and bottom_color row by row.
 * Used for title bars, desktop backgrounds, buttons.
 *
 * Color interpolation:
 *   for each row at position t in [0, h):
 *     r = top_r + (bottom_r - top_r) * t / h
 *     g = top_g + (bottom_g - top_g) * t / h
 *     b = top_b + (bottom_b - top_b) * t / h
 * ──────────────────────────────────────────────────────────── */
void fb_fill_gradient(int x, int y, int w, int h,
                      uint32_t top_color, uint32_t bottom_color)
{
    if (!g_active || h <= 0) return;

    int tr = (top_color >> 16) & 0xFF;
    int tg = (top_color >> 8)  & 0xFF;
    int tb =  top_color        & 0xFF;
    int br = (bottom_color >> 16) & 0xFF;
    int bg = (bottom_color >> 8)  & 0xFF;
    int bb =  bottom_color        & 0xFF;

    for (int row = 0; row < h; row++) {
        int r = tr + (br - tr) * row / h;
        int g = tg + (bg - tg) * row / h;
        int b = tb + (bb - tb) * row / h;
        fb_fill_rect(x, y + row, w, 1, RGB(r, g, b));
    }
}

/* ─────────────────────────────────────────────────────────────
 * fb_clear — fill entire screen with one color
 * ──────────────────────────────────────────────────────────── */
void fb_clear(uint32_t color)
{
    if (!g_active) return;
    fb_fill_rect(0, 0, (int)g_width, (int)g_height, color);
}

/* ─────────────────────────────────────────────────────────────
 * fb_blit — copy a pixel buffer to screen
 *
 * src       = array of uint32_t pixel values
 * src_pitch = number of uint32_t values per row in src
 * ──────────────────────────────────────────────────────────── */
void fb_blit(int dx, int dy, int w, int h,
             const uint32_t* src, int src_pitch)
{
    if (!g_active) return;
    for (int row = 0; row < h; row++) {
        int screen_y = dy + row;
        if (screen_y < 0 || (uint32_t)screen_y >= g_height) continue;
        for (int col = 0; col < w; col++) {
            int screen_x = dx + col;
            if (screen_x < 0 || (uint32_t)screen_x >= g_width) continue;
            g_fb[(uint32_t)screen_y * g_pitch4 + (uint32_t)screen_x] =
                src[row * src_pitch + col];
        }
    }
}
