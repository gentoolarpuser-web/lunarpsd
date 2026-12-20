#pragma once
#include <stdint.h>

/* COM1 (0x3F8) polled serial logger — M1 debug channel. */
void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
void serial_print_hex64(uint64_t value);
void serial_printf(const char *fmt, ...);
