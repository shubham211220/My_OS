/*
 * MyOS — PS/2 Mouse Driver Implementation
 * File: kernel/drivers/mouse.c
 *
 * Initializes the PS/2 mouse via the 8042 controller and
 * processes 3-byte movement/button packets on IRQ12.
 */
#include "mouse.h"
#include "pic.h"
#include "../idt/idt.h"
#include "../kernel.h"

/* ── PS/2 Controller ports ─────────────────────────────────── */
#define PS2_DATA    0x60
#define PS2_CMD     0x64
#define PS2_STATUS  0x64

/* ── Private state ─────────────────────────────────────────── */
static mouse_state_t g_mouse = {0};
static int  g_screen_w = 1024;
static int  g_screen_h = 768;

/* Packet assembly: we get 3 bytes per mouse event */
static uint8_t g_packet[3];
static int     g_packet_idx = 0;

/* ── Low-level PS/2 helpers ────────────────────────────────── */

/* Wait until PS/2 input buffer is empty (bit 1 of status = 0) */
static void ps2_wait_write(void) {
    int timeout = 100000;
    while ((inb(PS2_STATUS) & 0x02) && --timeout);
}

/* Wait until PS/2 output buffer has data (bit 0 of status = 1) */
static void ps2_wait_read(void) {
    int timeout = 100000;
    while (!(inb(PS2_STATUS) & 0x01) && --timeout);
}

/* Send a command byte to the PS/2 controller (port 0x64) */
static void ps2_cmd(uint8_t cmd) {
    ps2_wait_write();
    outb(PS2_CMD, cmd);
}

/* Send a data byte to the PS/2 data port (port 0x60) */
static void ps2_write(uint8_t data) {
    ps2_wait_write();
    outb(PS2_DATA, data);
}

/* Read a byte from the PS/2 data port */
static uint8_t ps2_read(void) {
    ps2_wait_read();
    return inb(PS2_DATA);
}

/* Send a byte directly to the MOUSE (not keyboard).
 * Must prefix with 0xD4 to tell the PS/2 controller
 * to route the next byte to port 2 (mouse). */
static void mouse_write(uint8_t data) {
    ps2_cmd(0xD4);   /* Route next byte to mouse port */
    ps2_write(data);
}

/* ── mouse_irq_handler ─────────────────────────────────────── */
/*
 * Called on every IRQ12 (mouse interrupt).
 * Assembles 3-byte packets then processes movement + buttons.
 *
 * Packet structure (byte 0 flags):
 *   Bit 7: Y overflow   (movement too large, discard)
 *   Bit 6: X overflow   (movement too large, discard)
 *   Bit 5: Y sign bit   (1 = negative Y delta)
 *   Bit 4: X sign bit   (1 = negative X delta)
 *   Bit 3: Always 1     (sync bit — verify alignment)
 *   Bit 2: Middle button
 *   Bit 1: Right button
 *   Bit 0: Left button
 */
void mouse_irq_handler(void) {
    uint8_t data = inb(PS2_DATA);

    /* Byte 0: must have bit 3 set for synchronization */
    if (g_packet_idx == 0 && !(data & 0x08)) {
        /* Discard — not a valid packet start */
        return;
    }

    g_packet[g_packet_idx++] = data;

    if (g_packet_idx == 3) {
        /* Full packet received — process it */
        g_packet_idx = 0;

        uint8_t flags = g_packet[0];

        /* Discard if overflow bits set */
        if (flags & 0xC0) return;

        /* X delta: signed 9-bit (bit 4 of flags = sign) */
        int dx = (int)g_packet[1];
        if (flags & 0x10) dx -= 256;   /* Sign-extend */

        /* Y delta: signed 9-bit (bit 5 of flags = sign) */
        /* IMPORTANT: PS/2 Y is inverted vs screen coords */
        int dy = (int)g_packet[2];
        if (flags & 0x20) dy -= 256;
        dy = -dy;   /* Flip: mouse up = cursor up */

        /* Update position */
        g_mouse.prev_buttons = g_mouse.buttons;
        g_mouse.dx = dx;
        g_mouse.dy = dy;
        g_mouse.x += dx;
        g_mouse.y += dy;

        /* Clamp to screen */
        if (g_mouse.x < 0)              g_mouse.x = 0;
        if (g_mouse.y < 0)              g_mouse.y = 0;
        if (g_mouse.x >= g_screen_w)    g_mouse.x = g_screen_w - 1;
        if (g_mouse.y >= g_screen_h)    g_mouse.y = g_screen_h - 1;

        /* Button state */
        g_mouse.buttons = flags & 0x07;
        g_mouse.left_clicked  = (g_mouse.buttons & MOUSE_BTN_LEFT) &&
                               !(g_mouse.prev_buttons & MOUSE_BTN_LEFT);
        g_mouse.left_released = !(g_mouse.buttons & MOUSE_BTN_LEFT) &&
                                 (g_mouse.prev_buttons & MOUSE_BTN_LEFT);
    }

    pic_send_eoi(12);   /* Acknowledge IRQ12 */
}

/* ── IRQ12 wrapper (called from IDT) ───────────────────────── */
static void irq12_handler(registers_t* r) {
    (void)r;
    mouse_irq_handler();
}

/* ── mouse_init ─────────────────────────────────────────────── */
void mouse_init(void) {
    /* 1. Enable PS/2 port 2 (mouse port)
     *    Command 0xA8 = "Enable Mouse Interface" */
    ps2_cmd(0xA8);

    /* 2. Enable mouse interrupt (IRQ12)
     *    Read Compaq Status Byte (cmd 0x20), set bit 1, write back (cmd 0x60) */
    ps2_cmd(0x20);          /* Request current config byte */
    uint8_t cfg = ps2_read();
    cfg |= 0x02;            /* Set bit 1: enable mouse IRQ (IRQ12) */
    cfg &= ~0x20;           /* Clear bit 5: disable mouse clock disable */
    ps2_cmd(0x60);          /* Write config byte command */
    ps2_write(cfg);

    /* 3. Send 0xF4 to mouse = "Enable Data Reporting"
     *    Without this, the mouse is initialized but won't send packets */
    mouse_write(0xF4);
    ps2_read();             /* Discard ACK (0xFA) */

    /* 4. Register IRQ12 handler and unmask IRQ12 in PIC */
    irq_register_handler(12, irq12_handler);
    pic_clear_mask(12);

    /* Start cursor in center */
    g_mouse.x = g_screen_w / 2;
    g_mouse.y = g_screen_h / 2;
}

void mouse_set_bounds(int w, int h) {
    g_screen_w = w;
    g_screen_h = h;
}

const mouse_state_t* mouse_get_state(void) {
    return &g_mouse;
}
