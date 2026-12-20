#pragma once

/* PS/2 keyboard (Scancode Set 1) on IRQ1. Register the handler and
 * unmask IRQ1; characters land in a ring buffer read by
 * keyboard_getchar(). */
void keyboard_init(void);

/* Blocking read: returns one typed character ('\n' for Enter,
 * '\b' for Backspace). Waits with hlt, so interrupts (sti) must
 * be enabled. */
char keyboard_getchar(void);
