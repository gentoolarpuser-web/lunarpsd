#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Basic kernel heap over a contiguous PMM carve-out (16 MiB):
 * first-fit free list with splitting and coalescing, 16-byte
 * aligned allocations. kmalloc(0) behaves like kmalloc(16).
 * Not interrupt-safe in 0.1.0 (callers are boot/shell context). */
void heap_init(void);
void *kmalloc(size_t size);
void kfree(void *ptr);

uint64_t heap_total_memory(void);
uint64_t heap_free_memory(void); /* sum of free-block payload sizes */
