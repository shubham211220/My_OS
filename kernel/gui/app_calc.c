/*
 * MyOS — GUI Calculator Application
 * File: kernel/gui/app_calc.c
 *
 * A simple 4-function calculator rendered using the GUI
 * primitives. Demonstrates how to build a real GUI app
 * using only our framebuffer/font/wm/gui APIs.
 *
 * Layout (inside a 220×280 window):
 *   Display area (top 60px): shows current number
 *   Button grid (4×5): 0-9, +, -, *, /, =, C
 */
#include "app_calc.h"
#include "gui.h"
#include "font.h"
#include "framebuffer.h"
#include "wm.h"

/* ── Calculator state ──────────────────────────────────────── */
static int     g_win_id  = -1;
static int32_t g_accum   = 0;
static int32_t g_input   = 0;
static char    g_op      = 0;
static bool    g_new_num = true;
static char    g_disp[32];  /* Display string */

/* Window position/size */
#define CALC_X  800
#define CALC_Y  300
#define CALC_W  220
#define CALC_H  280
#define DISP_H  50
#define BTN_W   48
#define BTN_H   38
#define BTN_PAD 6

/* ── Simple number → string ────────────────────────────────── */
static void _int_to_str(int v, char* buf) {
    if (v == 0) { buf[0]='0'; buf[1]=0; return; }
    int neg = (v < 0); if (neg) v = -v;
    char tmp[12]; int i = 0;
    while (v) { tmp[i++] = '0' + v % 10; v /= 10; }
    if (neg) tmp[i++] = '-';
    int j = 0;
    for (int k = i-1; k >= 0; k--) buf[j++] = tmp[k];
    buf[j] = 0;
}

/* ── Draw the entire calculator UI ─────────────────────────── */
static void calc_redraw(void) {
    window_t* w = wm_get(g_win_id);
    if (!w) return;

    int wx = w->x, wy = w->y;

    /* Display background */
    fb_fill_rect(wx + 4, wy + 4, CALC_W - 8, DISP_H - 4,
                 RGB(0x10, 0x10, 0x18));
    fb_draw_rect(wx + 4, wy + 4, CALC_W - 8, DISP_H - 4,
                 COLOR_ACCENT);

    /* Display text (right-aligned) */
    int tw = font_str_width(g_disp);
    font_draw_str(wx + CALC_W - 12 - tw,
                  wy + DISP_H/2 - FONT_H/2,
                  g_disp, COLOR_ACCENT2, 0);

    /* Button grid */
    const char* labels[] = {
        "7","8","9","/",
        "4","5","6","*",
        "1","2","3","-",
        "C","0","=","+"
    };
    uint32_t colors[] = {
        COLOR_BTNBG, COLOR_BTNBG, COLOR_BTNBG, COLOR_ACCENT,
        COLOR_BTNBG, COLOR_BTNBG, COLOR_BTNBG, COLOR_ACCENT,
        COLOR_BTNBG, COLOR_BTNBG, COLOR_BTNBG, COLOR_ACCENT,
        COLOR_CLOSE_BTN, COLOR_BTNBG, RGB(0x44,0x88,0x44), COLOR_ACCENT,
    };

    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int bx = wx + BTN_PAD + c * (BTN_W + BTN_PAD);
            int by = wy + DISP_H + BTN_PAD + r * (BTN_H + BTN_PAD);
            gui_button(bx, by, BTN_W, BTN_H,
                       labels[r*4+c], colors[r*4+c], COLOR_WHITE);
        }
    }
}

/* ── Handle a button press by label ────────────────────────── */
static void calc_press(const char* label) {
    char ch = label[0];

    if (ch >= '0' && ch <= '9') {
        int digit = ch - '0';
        if (g_new_num) {
            g_input   = digit;
            g_new_num = false;
        } else {
            g_input = g_input * 10 + digit;
        }
        _int_to_str((int)g_input, g_disp);

    } else if (ch == 'C') {
        g_accum = 0; g_input = 0; g_op = 0; g_new_num = true;
        g_disp[0]='0'; g_disp[1]=0;

    } else if (ch == '=') {
        int32_t result = g_accum;
        if      (g_op == '+') result = g_accum + g_input;
        else if (g_op == '-') result = g_accum - g_input;
        else if (g_op == '*') result = g_accum * g_input;
        else if (g_op == '/') {
            if (g_input != 0) result = g_accum / g_input;
            else { g_disp[0]='E'; g_disp[1]='r'; g_disp[2]='r'; g_disp[3]=0;
                   calc_redraw(); return; }
        } else result = g_input;
        g_accum = result; g_input = 0; g_new_num = true;
        _int_to_str((int)result, g_disp);

    } else if (ch=='+'||ch=='-'||ch=='*'||ch=='/') {
        if (!g_new_num) g_accum = g_input;
        g_op = ch; g_new_num = true;
        _int_to_str((int)g_accum, g_disp);
    }

    calc_redraw();
}

/* ── Public API ─────────────────────────────────────────────── */
void app_calc_open(void) {
    if (g_win_id >= 0) { wm_focus(g_win_id); return; }
    g_win_id = wm_create(CALC_X, CALC_Y, CALC_W, CALC_H, "Calculator");
    g_disp[0]='0'; g_disp[1]=0;
    calc_redraw();
}

bool app_calc_is_open(void) { return g_win_id >= 0; }

void app_calc_tick(void) {
    if (g_win_id < 0 || !wm_get(g_win_id)) {
        g_win_id = -1; return;
    }
    /* Hit test mouse click against buttons */
    const mouse_state_t* m = mouse_get_state();
    if (!m->left_clicked) return;

    window_t* w = wm_get(g_win_id);
    if (!w) return;

    const char* labels[] = {
        "7","8","9","/",
        "4","5","6","*",
        "1","2","3","-",
        "C","0","=","+"
    };
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int bx = w->x + BTN_PAD + c * (BTN_W + BTN_PAD);
            int by = w->y + DISP_H + BTN_PAD + r * (BTN_H + BTN_PAD);
            if (m->x >= bx && m->x < bx + BTN_W &&
                m->y >= by && m->y < by + BTN_H) {
                calc_press(labels[r*4+c]);
                return;
            }
        }
    }
}
