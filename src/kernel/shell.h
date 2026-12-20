#pragma once
#include <stdint.h>
#include <stddef.h>
#include "../fs/ramfs.h"

/* Ring-0 interactive shell: prompt, line editing, dispatch.
 * Output goes to the framebuffer and is mirrored to serial so
 * headless QEMU (-serial stdio) runs are readable. */
void shell_run(void) __attribute__((noreturn));

void shell_print(const char *s);
void shell_println(const char *s); /* s (if non-NULL) + newline */
void shell_print_bytes(const void *data, size_t len);

void shell_get_cursor(uint32_t *x, uint32_t *y);
void shell_set_cursor(uint32_t x, uint32_t y);

/* Capture console output (LunarDream's embedded terminal). Pass NULL
 * to restore normal framebuffer/serial output. */
typedef void (*shell_output_fn)(char c);
void shell_set_output(shell_output_fn fn);

/* Current working directory (prompt shows `lunar:<path>> `). */
struct ramfs_node *shell_cwd(void);
const char *shell_cwd_path(void);
int shell_set_cwd(struct ramfs_node *node); /* 0 on success */
void shell_print_dec(uint64_t value);
void shell_print_hex(uint64_t value); /* 0x followed by 16 hex digits */
void shell_clear(void);
