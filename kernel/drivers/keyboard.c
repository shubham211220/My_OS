/*
 * MyOS — PS/2 Keyboard Driver
 * File: kernel/drivers/keyboard.c
 *
 * ═══════════════════════════════════════════════════════════
 * HOW PS/2 KEYBOARD WORKS:
 *
 * When a key is pressed or released, the keyboard controller
 * (8042 chip) generates an IRQ1. The CPU jumps to our handler.
 * We read a SCAN CODE from port 0x60.
 *
 * Scan codes:
 *   - Make code: sent when key is PRESSED  (e.g., 'A' = 0x1E)
 *   - Break code: sent when key is RELEASED (= make code | 0x80)
 *
 * Example: pressing then releasing 'A':
 *   Receive: 0x1E (make — pressed)
 *   Receive: 0x9E (break — released = 0x1E | 0x80)
 *
 * PORTS:
 *   0x60 = Data port (read scan code here)
 *   0x64 = Status/Command port
 *
 * We convert scan codes to ASCII using a lookup table.
 * We also track SHIFT key state for uppercase letters.
 * ═══════════════════════════════════════════════════════════
 */

#include "keyboard.h"
#include "pic.h"
#include "../kernel.h"
#include "../idt/idt.h"

#define KEYBOARD_DATA_PORT   0x60
#define KEYBOARD_STATUS_PORT 0x64

/* ── Scan code → ASCII lookup table (US QWERTY layout) ─────── */
/*
 * Index = scan code (0x00–0x58)
 * Value = ASCII character (0 = non-printable key)
 * This is the Set 1 scan code table used by most BIOSes.
 */
static const char scancode_to_ascii[] = {
/*  0     1     2     3     4     5     6     7   */
    0,    0,   '1',  '2',  '3',  '4',  '5',  '6',
/*  8     9     A     B     C     D     E     F   */
   '7',  '8',  '9',  '0',  '-',  '=',  '\b',  '\t',
/*  10    11    12    13    14    15    16    17  */
   'q',  'w',  'e',  'r',  't',  'y',  'u',  'i',
/*  18    19    1A    1B    1C    1D    1E    1F  */
   'o',  'p',  '[',  ']',  '\n',  0,   'a',  's',
/*  20    21    22    23    24    25    26    27  */
   'd',  'f',  'g',  'h',  'j',  'k',  'l',  ';',
/*  28    29    2A    2B    2C    2D    2E    2F  */
   '\'',  '`',  0,   '\\', 'z',  'x',  'c',  'v',
/*  30    31    32    33    34    35    36    37  */
   'b',  'n',  'm',  ',',  '.',  '/',   0,   '*',
/*  38    39    3A  */
    0,   ' ',   0
};

/* Shifted versions (when Shift is held) */
static const char scancode_to_ascii_shifted[] = {
    0,    0,   '!',  '@',  '#',  '$',  '%',  '^',
   '&',  '*',  '(',  ')',  '_',  '+',  '\b', '\t',
   'Q',  'W',  'E',  'R',  'T',  'Y',  'U',  'I',
   'O',  'P',  '{',  '}',  '\n',  0,   'A',  'S',
   'D',  'F',  'G',  'H',  'J',  'K',  'L',  ':',
   '"',  '~',   0,   '|',  'Z',  'X',  'C',  'V',
   'B',  'N',  'M',  '<',  '>',  '?',   0,   '*',
    0,   ' ',   0
};

/* ── Keyboard state ─────────────────────────────────────────── */
static bool shift_pressed = false;
static bool caps_lock     = false;

/*
 * Circular buffer to store pressed keys.
 * The interrupt handler writes to it; keyboard_getchar() reads from it.
 * This decouples interrupt handling from the main loop.
 */
#define KEY_BUFFER_SIZE 256
static char key_buffer[KEY_BUFFER_SIZE];
static int  buf_read  = 0;
static int  buf_write = 0;

static void buffer_push(char c) {
    int next = (buf_write + 1) % KEY_BUFFER_SIZE;
    if (next != buf_read) {         /* Don't overwrite if buffer full */
        key_buffer[buf_write] = c;
        buf_write = next;
    }
}

/* ── keyboard_callback: IRQ1 handler ───────────────────────── */
static void keyboard_callback(registers_t* regs) {
    (void)regs;

    /* Read the scan code from the keyboard data port */
    uint8_t scancode = inb(KEYBOARD_DATA_PORT);

    /* Check if this is a key RELEASE (break code has bit 7 set) */
    if (scancode & 0x80) {
        /* Key released — strip the break code bit to get make code */
        uint8_t make = scancode & 0x7F;
        /* Track shift key releases */
        if (make == 0x2A || make == 0x36) {   /* Left or right shift */
            shift_pressed = false;
        }
        return;     /* Ignore release events for now */
    }

    /* Key PRESSED — handle special keys */
    switch (scancode) {
        case 0x2A:  /* Left Shift */
        case 0x36:  /* Right Shift */
            shift_pressed = true;
            return;

        case 0x3A:  /* Caps Lock */
            caps_lock = !caps_lock;
            return;

        case 0x01:  /* Escape */
            buffer_push(27);    /* ESC character */
            return;

        default: break;
    }

    /* Convert scan code to ASCII */
    if (scancode < sizeof(scancode_to_ascii)) {
        char c;
        bool use_upper = shift_pressed ^ caps_lock;

        if (use_upper) {
            c = scancode_to_ascii_shifted[scancode];
        } else {
            c = scancode_to_ascii[scancode];
        }

        if (c != 0) {
            buffer_push(c);     /* Add to keyboard buffer */
        }
    }
}

/* ── keyboard_init: Register IRQ1 handler ──────────────────── */
void keyboard_init(void) {
    irq_register_handler(1, keyboard_callback);
    pic_clear_mask(1);      /* Unmask IRQ1 (keyboard) */
}

/* ── keyboard_getchar: Get next character (blocking) ───────── */
char keyboard_getchar(void) {
    /* Wait until a character is in the buffer */
    while (buf_read == buf_write) {
        __asm__ volatile ("hlt");   /* Sleep until next interrupt */
    }
    char c = key_buffer[buf_read];
    buf_read = (buf_read + 1) % KEY_BUFFER_SIZE;
    return c;
}

/* ── keyboard_haschar: Check if character is available ──────── */
bool keyboard_haschar(void) {
    return buf_read != buf_write;
}
