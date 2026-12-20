#include "keyboard.h"
#include "mouse.h"
#include "../cpu/io.h"
#include "../cpu/idt.h"
#include "../cpu/pic.h"
#include "../cpu/isr.h"
#include "serial.h"

#define KEYBOARD_DATA 0x60
#define KEYBOARD_STATUS 0x64

#define SCAN_LSHIFT 0x2A
#define SCAN_RSHIFT 0x36
#define SCAN_CAPS   0x3A
#define SCAN_BACKSPACE 0x0E
#define SCAN_TAB    0x0F
#define SCAN_ENTER  0x1C
#define SCAN_CTRL   0x1D
#define SCAN_ALT    0x38
#define SCAN_EXT    0xE0
#define SCAN_EXT_UP    0x48
#define SCAN_EXT_DOWN  0x50
#define SCAN_EXT_LEFT  0x4B
#define SCAN_EXT_RIGHT 0x4D
#define SCAN_EXT_DELETE 0x53

static const char key_unshifted[128] = {
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5',
    [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0',
    [0x0C] = '-', [0x0D] = '=',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l',
    [0x27] = ';', [0x28] = '\'', [0x29] = '`',
    [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm',
    [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x37] = '*',
    [0x39] = ' ',
};

static const char key_shifted[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
    [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
    [0x0C] = '_', [0x0D] = '+',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '{', [0x1B] = '}',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L',
    [0x27] = ':', [0x28] = '"', [0x29] = '~',
    [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = 'M',
    [0x33] = '<', [0x34] = '>', [0x35] = '?',
    [0x37] = '*',
    [0x39] = ' ',
};

#define BUFFER_SIZE 256
static volatile int buffer[BUFFER_SIZE];
static volatile uint32_t buffer_head; /* next write */
static volatile uint32_t buffer_tail; /* next read */

static int left_shift;
static int right_shift;
static int caps_lock;
static int ctrl;
static int alt;
static int extended;

int keyboard_alt_held(void)
{
    return alt;
}

static void buffer_push(int key)
{
    uint32_t next = (buffer_head + 1) % BUFFER_SIZE;
    if (next == buffer_tail)
        return; /* full: drop the keystroke */
    buffer[buffer_head] = key;
    buffer_head = next;
}

int keyboard_getkey(void)
{
    while (buffer_head == buffer_tail)
        __asm__ volatile ("hlt");
    int key = buffer[buffer_tail];
    buffer_tail = (buffer_tail + 1) % BUFFER_SIZE;
    return key;
}

int keyboard_pending(void)
{
    return buffer_head != buffer_tail;
}

int keyboard_trygetkey(int *key)
{
    if (buffer_head == buffer_tail)
        return 0;
    *key = buffer[buffer_tail];
    buffer_tail = (buffer_tail + 1) % BUFFER_SIZE;
    return 1;
}

void ps2_irq_dispatch(void)
{
    /* Drain the controller: an IRQ for one device can arrive while the
     * other device's byte is queued first, and a byte left behind may
     * never get another IRQ edge. Route every byte by its status bit. */
    for (int i = 0; i < 32; i++) {
        uint8_t status = inb(KEYBOARD_STATUS);
        if ((status & 0x01) == 0)
            return;
        uint8_t data = inb(KEYBOARD_DATA);
        if (status & 0x20)
            mouse_handle_byte(data);
        else
            keyboard_handle_scancode(data);
    }
}

static void keyboard_irq_handler(struct interrupt_frame *frame)
{
    (void)frame;
    ps2_irq_dispatch();
}

void keyboard_handle_scancode(uint8_t scancode)
{

    if (extended) {
        extended = 0;
        if (scancode == SCAN_CTRL) { /* right Ctrl make */
            ctrl = 1;
            return;
        }
        if (scancode == (uint8_t)(SCAN_CTRL | 0x80)) { /* right Ctrl break */
            ctrl = 0;
            return;
        }
        if (scancode & 0x80)
            return; /* other extended releases */
        switch (scancode) {
        case SCAN_EXT_UP: buffer_push(KEY_UP); break;
        case SCAN_EXT_DOWN: buffer_push(KEY_DOWN); break;
        case SCAN_EXT_LEFT: buffer_push(KEY_LEFT); break;
        case SCAN_EXT_RIGHT: buffer_push(KEY_RIGHT); break;
        case SCAN_EXT_DELETE: buffer_push(KEY_DELETE); break;
        default: break;
        }
        return;
    }
    if (scancode == SCAN_EXT) {
        extended = 1;
        return;
    }

    if (scancode & 0x80) { /* break code: key released */
        uint8_t code = scancode & 0x7F;
        if (code == SCAN_LSHIFT)
            left_shift = 0;
        else if (code == SCAN_RSHIFT)
            right_shift = 0;
        else if (code == SCAN_CTRL)
            ctrl = 0;
        else if (code == SCAN_ALT)
            alt = 0;
        return;
    }

    /* Alt combinations become special key codes (unless the key is
     * itself a modifier). */
    if (alt && scancode != SCAN_ALT && scancode != SCAN_LSHIFT &&
        scancode != SCAN_RSHIFT && scancode != SCAN_CTRL) {
        int shift = left_shift || right_shift;
        buffer_push((shift ? KEY_ALT_SHIFT_BASE : KEY_ALT_BASE) + scancode);
        return;
    }

    switch (scancode) {
    case SCAN_LSHIFT:
        left_shift = 1;
        return;
    case SCAN_RSHIFT:
        right_shift = 1;
        return;
    case SCAN_CAPS:
        caps_lock = !caps_lock;
        return;
    case SCAN_CTRL:
        ctrl = 1;
        return;
    case SCAN_ALT:
        alt = 1;
        return;
    case SCAN_ENTER:
        buffer_push('\n');
        return;
    case SCAN_BACKSPACE:
        buffer_push('\b');
        return;
    case SCAN_TAB:
        buffer_push('\t');
        return;
    default:
        break;
    }

    int shift = left_shift || right_shift;
    char base = key_unshifted[scancode];
    char shifted = key_shifted[scancode];
    if (ctrl && base >= 'a' && base <= 'z') {
        buffer_push(base - 'a' + 1); /* Ctrl+letter control code */
        return;
    }
    char c = 0;
    if (base >= 'a' && base <= 'z')
        c = (shift ^ caps_lock) ? shifted : base;
    else
        c = shift ? shifted : base;
    if (c)
        buffer_push(c);
}

void keyboard_init(void)
{
    while (inb(KEYBOARD_STATUS) & 0x01)
        (void)inb(KEYBOARD_DATA); /* flush stale bytes */
    irq_register_handler(1, keyboard_irq_handler);
    pic_set_mask(1, 0);
}
