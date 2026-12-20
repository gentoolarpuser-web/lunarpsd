#pragma once
#include <linux/types.h>

#define BIT(n) (1ul << (n))
#define BIT_ULL(n) (1ull << (n))
#define BITS_PER_LONG 64
#define GENMASK(h, l) (((~0ul) << (l)) & (~0ul >> (BITS_PER_LONG - 1 - (h))))
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)

static inline void set_bit(long nr, volatile unsigned long *addr)
{
    addr[nr / 64] |= (1ul << (nr % 64));
}

static inline void clear_bit(long nr, volatile unsigned long *addr)
{
    addr[nr / 64] &= ~(1ul << (nr % 64));
}

static inline int test_bit(long nr, const volatile unsigned long *addr)
{
    return (int)((addr[nr / 64] >> (nr % 64)) & 1ul);
}

static inline int test_and_set_bit(long nr, volatile unsigned long *addr)
{
    int old = test_bit(nr, addr);
    set_bit(nr, addr);
    return old;
}

static inline int test_and_clear_bit(long nr, volatile unsigned long *addr)
{
    int old = test_bit(nr, addr);
    clear_bit(nr, addr);
    return old;
}

static inline unsigned int fls(unsigned int x)
{
    unsigned int r = 0;
    if (!x)
        return 0;
    while (x >>= 1)
        r++;
    return r + 1;
}

static inline unsigned long __ffs(unsigned long word)
{
    unsigned long n = 0;
    while (!(word & 1)) {
        word >>= 1;
        n++;
    }
    return n;
}
