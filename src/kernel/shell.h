#pragma once
#include <stdint.h>

/* Ring-0 interactive shell: prompt, line editing, dispatch.
 * Output goes to the framebuffer and is mirrored to serial so
 * headless QEMU (-serial stdio) runs are readable. */
void shell_run(void) __attribute__((noreturn));

void shell_print(const char *s);
void shell_println(const char *s); /* s (if non-NULL) + newline */
void shell_print_dec(uint64_t value);
void shell_print_hex(uint64_t value); /* 0x followed by 16 hex digits */
void shell_clear(void);
