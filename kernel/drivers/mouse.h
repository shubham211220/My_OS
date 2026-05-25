/*
 * MyOS — PS/2 Mouse Driver
 * File: kernel/drivers/mouse.h
 *
 * ═══════════════════════════════════════════════════════════
 * HOW PS/2 MOUSE WORKS:
 *
 *   The PS/2 mouse sends 3-byte packets on IRQ12 (INT 44).
 *   Each packet contains:
 *     Byte 0: Flags  [Y-OVF|X-OVF|Y-SIGN|X-SIGN|1|MID|RIGHT|LEFT]
 *     Byte 1: X movement delta (signed, two's complement)
 *     Byte 2: Y movement delta (signed, two's complement)
 *
 *   Note: Y is INVERTED — positive delta = mouse moved UP on
 *   the physical table = cursor moves DOWN on screen.
 *
 * INITIALIZATION SEQUENCE:
 *   1. Enable PS/2 port 2 (mouse port) via PS/2 controller (0x64)
 *   2. Enable mouse IRQ (set bit 1 of compaq status byte)
 *   3. Send 0xF4 (Enable Data Reporting) to mouse
 *   4. Mouse starts sending packets on every movement/click
 *
 * PORT ADDRESSES:
 *   0x60 — PS/2 data port (read/write)
 *   0x64 — PS/2 command/status port
 * ═══════════════════════════════════════════════════════════
 */

#ifndef MOUSE_H
#define MOUSE_H

#include "../kernel.h"

/* Mouse button bitmask (from packet byte 0) */
#define MOUSE_BTN_LEFT   0x01
#define MOUSE_BTN_RIGHT  0x02
#define MOUSE_BTN_MIDDLE 0x04

typedef struct {
    int     x, y;           /* Current cursor position    */
    int     dx, dy;         /* Last movement delta        */
    uint8_t buttons;        /* Current button state       */
    uint8_t prev_buttons;   /* Button state last packet   */
    bool    left_clicked;   /* Left button just pressed   */
    bool    left_released;  /* Left button just released  */
} mouse_state_t;

/* Initialize PS/2 mouse and register IRQ12 handler */
void mouse_init(void);

/* Get current mouse state */
const mouse_state_t* mouse_get_state(void);

/* Clamp cursor to screen bounds (call after fb_init) */
void mouse_set_bounds(int w, int h);

/* Called by IRQ12 handler */
void mouse_irq_handler(void);

#endif
