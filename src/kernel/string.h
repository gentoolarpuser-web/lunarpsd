#pragma once
#include <stddef.h>

/* Freestanding string/memory helpers (no libc).
 * memset/memcpy/memmove symbols are also what GCC may emit calls
 * to even with -fno-builtin, so they must exist. */
void *memset(void *dst, int value, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
