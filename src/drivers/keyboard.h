#pragma once
#include <stdint.h>

/* PS/2 keyboard (Scancode Set 1) on IRQ1. Register the handler and
 * unmask IRQ1; key events land in a ring buffer read by
 * keyboard_getkey(). Ordinary keys return their ASCII character
 * ('\n' for Enter, '\b' for Backspace, control codes 1-26 for
 * Ctrl+letter); special keys return one of the KEY_* codes. */
#define KEY_UP    256
#define KEY_DOWN  257
#define KEY_LEFT  258
#define KEY_RIGHT 259
#define KEY_DELETE 260

/* Alt+<key> is reported as KEY_ALT_BASE + scancode (or
 * KEY_ALT_SHIFT_BASE + scancode when Shift is held too), so the WM
 * can bind Alt+Enter, Alt+Q, Alt+Tab, Alt+T, Alt+Shift+E. */
#define KEY_ALT_BASE 512
#define KEY_ALT_SHIFT_BASE 768

int keyboard_alt_held(void);

/* Both IRQ1 and IRQ12 call this: it reads one byte from the 8042 and
 * routes it to the keyboard or mouse by the status bit, so neither
 * device's byte can be stranded behind the other's IRQ. */
void ps2_irq_dispatch(void);
void keyboard_handle_scancode(uint8_t scancode);

void keyboard_init(void);

/* Blocking read of the next key event. Waits with hlt, so
 * interrupts (sti) must be enabled. */
int keyboard_getkey(void);

/* Non-blocking read: 1 and *key filled if an event is buffered,
 * 0 if none is available. Used by interactive full-screen apps. */
int keyboard_trygetkey(int *key);

/* 1 if at least one key event is buffered (poll(2) support). */
int keyboard_pending(void);
