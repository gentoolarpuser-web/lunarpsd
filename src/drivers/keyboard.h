#pragma once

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

void keyboard_init(void);

/* Blocking read of the next key event. Waits with hlt, so
 * interrupts (sti) must be enabled. */
int keyboard_getkey(void);

/* Non-blocking read: 1 and *key filled if an event is buffered,
 * 0 if none is available. Used by interactive full-screen apps. */
int keyboard_trygetkey(int *key);

/* 1 if at least one key event is buffered (poll(2) support). */
int keyboard_pending(void);
