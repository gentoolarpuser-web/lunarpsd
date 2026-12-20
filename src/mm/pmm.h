#pragma once
#include <stdint.h>
#include <stdbool.h>

/* Physical memory manager: a bitmap over the first 4 GiB of
 * physical memory (Vezer identity-maps only the low 4 GiB in
 * 0.1.0), built from the Multiboot2 memory map. The bitmap itself
 * is a static BSS array (128 KiB for 1M frames), so init needs no
 * allocator. Boot-time only in 0.1.0: not interrupt-safe. */
void pmm_init(uint64_t mb2_info_ptr);

/* Allocate one 4 KiB frame. Returns its physical address, or 0. */
uint64_t pmm_alloc_frame(void);

/* Allocate `count` physically contiguous frames. Returns the
 * base physical address, or 0 on failure / count == 0. */
uint64_t pmm_alloc_frames(uint32_t count);

/* Free frame(s) previously returned by the allocators above.
 * Misaligned addresses and double frees panic. */
void pmm_free_frame(uint64_t addr);
void pmm_free_frames(uint64_t addr, uint32_t count);

uint64_t pmm_free_frame_count(void);
uint64_t pmm_usable_frame_count(void); /* usable frames before reservations */
