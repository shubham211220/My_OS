/*
 * MyOS — Framebuffer Driver
 * File: kernel/gui/framebuffer.h
 *
 * ═══════════════════════════════════════════════════════════
 * THE FRAMEBUFFER:
 *
 *   After VESA VBE is set up by the bootloader, we have a
 *   linear framebuffer — a flat region of memory where every
 *   4 bytes = 1 pixel.
 *
 *   Pixel format (32bpp):
 *     Byte 0: Blue
 *     Byte 1: Green
 *     Byte 2: Red
 *     Byte 3: Reserved (alpha, ignored by most hardware)
 *
 *   Pixel at (x, y) is at:
 *     framebuffer + y * pitch + x * 4
 *
 *   Where "pitch" = bytes per horizontal row (may be > width*4
 *   due to hardware alignment padding).
 *
 * BOOT INFO STRUCTURE (written by bootloader at 0x7000):
 *
 *   [0x7000+0]  uint32_t fb_addr    ← physical framebuffer address
 *   [0x7000+4]  uint16_t width
 *   [0x7000+6]  uint16_t height
 *   [0x7000+8]  uint16_t pitch
 *   [0x7000+10] uint8_t  bpp
 *   [0x7000+12] uint32_t magic      ← 0xC0FFEE42 if VBE is valid
 * ═══════════════════════════════════════════════════════════
 */

#ifndef FRAMEBUFFER_H
#define FRAMEBUFFER_H

#include "../kernel.h"

/* ── BootInfo at 0x7000 ──────────────────────────────────── */
typedef struct {
    uint32_t fb_addr;   /* Physical framebuffer address        */
    uint16_t width;     /* Screen width in pixels              */
    uint16_t height;    /* Screen height in pixels             */
    uint16_t pitch;     /* Bytes per horizontal line           */
    uint8_t  bpp;       /* Bits per pixel (24 or 32)           */
    uint8_t  _pad;
    uint32_t magic;     /* 0xC0FFEE42 if VBE is valid          */
} __attribute__((packed)) boot_info_t;

#define BOOT_INFO_ADDR  0x7000
#define BOOT_INFO_MAGIC 0xC0FFEE42

/* ── Color macros (0xRRGGBB) ─────────────────────────────── */
#define RGB(r,g,b)     ((uint32_t)(((r)<<16)|((g)<<8)|(b)))
#define COLOR_BLACK     RGB(0x00, 0x00, 0x00)
#define COLOR_WHITE     RGB(0xFF, 0xFF, 0xFF)
#define COLOR_RED       RGB(0xFF, 0x40, 0x40)
#define COLOR_GREEN     RGB(0x50, 0xFF, 0x80)
#define COLOR_BLUE      RGB(0x40, 0x80, 0xFF)
#define COLOR_YELLOW    RGB(0xFF, 0xE0, 0x40)
#define COLOR_CYAN      RGB(0x40, 0xE0, 0xFF)
#define COLOR_MAGENTA   RGB(0xFF, 0x40, 0xE0)
#define COLOR_GRAY      RGB(0xA0, 0xA0, 0xA0)
#define COLOR_DARK_GRAY RGB(0x30, 0x30, 0x35)
#define COLOR_LIGHT_GRAY RGB(0xD0, 0xD0, 0xD8)

/* ── Desktop theme colors ─────────────────────────────────── */
#define COLOR_DESKTOP   RGB(0x1E, 0x1E, 0x2E)  /* Dark desktop    */
#define COLOR_TITLEBAR  RGB(0x28, 0x28, 0x3A)  /* Window title bg */
#define COLOR_TITLEBARF RGB(0x44, 0x44, 0x6A)  /* Focused title   */
#define COLOR_WINBG     RGB(0x24, 0x24, 0x32)  /* Window interior */
#define COLOR_WINBORDER RGB(0x55, 0x55, 0x88)  /* Window border   */
#define COLOR_ACCENT    RGB(0x7C, 0x6F, 0xFF)  /* Accent purple   */
#define COLOR_ACCENT2   RGB(0x44, 0xBF, 0xFF)  /* Accent cyan     */
#define COLOR_TEXT      RGB(0xFF, 0xFF, 0xFF)  /* Primary text    */
#define COLOR_TEXT_DIM  RGB(0x88, 0x88, 0xAA)  /* Dimmed text     */
#define COLOR_BTNBG     RGB(0x44, 0x44, 0x66)  /* Button bg       */
#define COLOR_BTNHOV    RGB(0x66, 0x66, 0x99)  /* Button hover    */
#define COLOR_CLOSE_BTN RGB(0xFF, 0x55, 0x55)  /* Close button    */
#define COLOR_MIN_BTN   RGB(0xFF, 0xC0, 0x30)  /* Minimize button */
#define COLOR_MAX_BTN   RGB(0x30, 0xCC, 0x60)  /* Maximize button */

/* ── Framebuffer API ─────────────────────────────────────── */
bool     fb_init(void);
bool     fb_available(void);
uint32_t fb_get_width(void);
uint32_t fb_get_height(void);

/* Primitives */
void fb_put_pixel(int x, int y, uint32_t color);
void fb_fill_rect(int x, int y, int w, int h, uint32_t color);
void fb_draw_rect(int x, int y, int w, int h, uint32_t color);
void fb_draw_line(int x0, int y0, int x1, int y1, uint32_t color);
void fb_fill_rounded_rect(int x, int y, int w, int h, int r, uint32_t color);
void fb_draw_circle(int cx, int cy, int radius, uint32_t color);
void fb_fill_circle(int cx, int cy, int radius, uint32_t color);

/* Gradient (vertical) */
void fb_fill_gradient(int x, int y, int w, int h,
                      uint32_t top_color, uint32_t bottom_color);

/* Blit / copy */
void fb_blit(int dx, int dy, int w, int h, const uint32_t* src, int src_pitch);

/* Screen clear */
void fb_clear(uint32_t color);

#endif /* FRAMEBUFFER_H */
