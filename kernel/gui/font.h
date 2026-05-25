/*
 * MyOS — PSF Font Renderer (Bitmap Font)
 * File: kernel/gui/font.h
 *
 * ═══════════════════════════════════════════════════════════
 * WHY A BITMAP FONT?
 *
 *   In graphics mode we have no BIOS text mode to fall back on.
 *   We must draw characters ourselves, pixel by pixel.
 *
 *   A bitmap font stores each character as a grid of bits.
 *   For an 8×16 font:
 *     - Each character = 16 bytes (one byte per row)
 *     - Each bit in a byte = one pixel
 *     - Bit 7 = leftmost pixel
 *
 *   To draw character 'A' at pixel (x, y):
 *     for row 0..15:
 *         byte = font_data['A' * 16 + row]
 *         for col 0..7:
 *             if bit (7-col) of byte is set:
 *                 draw pixel at (x + col, y + row)
 *
 * ═══════════════════════════════════════════════════════════
 */

#ifndef MYOS_FONT_H
#define MYOS_FONT_H

#include "../kernel.h"
#include "framebuffer.h"

#define FONT_W  8    /* Character width in pixels  */
#define FONT_H  16   /* Character height in pixels */

/* Draw a single character glyph */
void font_draw_char(int x, int y, char c, uint32_t fg, uint32_t bg);

/* Draw a null-terminated string */
void font_draw_str(int x, int y, const char* s, uint32_t fg, uint32_t bg);

/* Draw a string with transparent background (bg = 0 = skip) */
void font_draw_str_trans(int x, int y, const char* s, uint32_t fg);

/* Draw string centered in a box */
void font_draw_centered(int box_x, int box_y, int box_w, int box_h,
                        const char* s, uint32_t fg);

/* Measure string width in pixels */
int font_str_width(const char* s);

/* The 8x16 font bitmap data (256 chars × 16 bytes) */
extern const uint8_t g_font8x16[256 * 16];

#endif /* MYOS_FONT_H */
