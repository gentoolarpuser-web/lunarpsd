#pragma once
#include <linux/types.h>

/* The Vezer kernel identity-maps the first 4 GiB, so "ioremap" is a
 * validated physical-to-virtual identity cast; MMIO is then plain
 * volatile access. */
void *ioremap(unsigned long phys_addr, unsigned long size);
void iounmap(const volatile void *addr);

static inline u8 readb(const volatile void *addr)
{
    return *(const volatile u8 *)addr;
}

static inline u16 readw(const volatile void *addr)
{
    return *(const volatile u16 *)addr;
}

static inline u32 readl(const volatile void *addr)
{
    return *(const volatile u32 *)addr;
}

static inline u64 readq(const volatile void *addr)
{
    return *(const volatile u64 *)addr;
}

static inline void writeb(u8 value, volatile void *addr)
{
    *(volatile u8 *)addr = value;
}

static inline void writew(u16 value, volatile void *addr)
{
    *(volatile u16 *)addr = value;
}

static inline void writel(u32 value, volatile void *addr)
{
    *(volatile u32 *)addr = value;
}

static inline void writeq(u64 value, volatile void *addr)
{
    *(volatile u64 *)addr = value;
}

static inline void memcpy_fromio(void *dst, const volatile void *src, size_t n)
{
    const volatile u8 *s = src;
    u8 *d = dst;
    while (n--)
        *d++ = *s++;
}

static inline void memcpy_toio(volatile void *dst, const void *src, size_t n)
{
    volatile u8 *d = dst;
    const u8 *s = src;
    while (n--)
        *d++ = *s++;
}
