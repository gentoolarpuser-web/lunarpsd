#include "serial.h"
#include <stdarg.h>
#include <stddef.h>

#define COM1 0x3F8

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

void serial_init(void)
{
    outb(COM1 + 1, 0x00); /* disable interrupts */
    outb(COM1 + 3, 0x80); /* DLAB on: set divisor */
    outb(COM1 + 0, 3);    /* divisor 3 -> 38400 baud */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8 bits, no parity, 1 stop bit */
    outb(COM1 + 2, 0xC7); /* FIFO on, clear, 14-byte threshold */
    outb(COM1 + 4, 0x0B); /* RTS + DTR + OUT2 */
}

void serial_putc(char c)
{
    if (c == '\n')
        serial_putc('\r');
    while ((inb(COM1 + 5) & 0x20) == 0)
        ;
    outb(COM1 + 0, (uint8_t)c);
}

void serial_puts(const char *s)
{
    while (*s)
        serial_putc(*s++);
}

void serial_print_hex64(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    serial_puts("0x");
    for (int shift = 60; shift >= 0; shift -= 4)
        serial_putc(digits[(value >> shift) & 0xF]);
}

static void print_u64(uint64_t value, unsigned base, int upper)
{
    char buf[24];
    int i = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

    if (value == 0) {
        serial_putc('0');
        return;
    }
    while (value) {
        buf[i++] = digits[value % base];
        value /= base;
    }
    while (i > 0)
        serial_putc(buf[--i]);
}

void serial_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            serial_putc(*p);
            continue;
        }
        p++;
        switch (*p) {
        case '\0':
            serial_putc('%');
            goto done;
        case '%':
            serial_putc('%');
            break;
        case 'c':
            serial_putc((char)va_arg(ap, int));
            break;
        case 's':
            serial_puts(va_arg(ap, const char *));
            break;
        case 'x':
            print_u64(va_arg(ap, unsigned int), 16, 0);
            break;
        case 'X':
            print_u64(va_arg(ap, unsigned int), 16, 1);
            break;
        case 'u':
            print_u64(va_arg(ap, unsigned int), 10, 0);
            break;
        case 'd': {
            int v = va_arg(ap, int);
            if (v < 0) {
                serial_putc('-');
                print_u64((uint64_t)(-(int64_t)v), 10, 0);
            } else {
                print_u64((uint64_t)(unsigned int)v, 10, 0);
            }
            break;
        }
        default:
            serial_putc('%');
            serial_putc(*p);
            break;
        }
    }
done:
    va_end(ap);
}
