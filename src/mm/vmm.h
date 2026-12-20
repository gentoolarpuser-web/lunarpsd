#pragma once
#include <stdint.h>
#include <stddef.h>

/* User address spaces. The kernel keeps its own identity-mapped page
 * tables (low 4 GiB). Each process gets a private PML4 that:
 *   - identity-maps the kernel entry code/stack region (first 4 MiB,
 *     supervisor-only) so SYSCALL/IRQ entry can execute before
 *     switching to the kernel CR3,
 *   - maps user pages (USER bit) anywhere else in the lower half.
 * The kernel switches to the process CR3 only while user code runs.
 * Frames are tracked so destroy returns everything to the PMM. */

#define USER_MIN_ADDR 0x400000ull
#define USER_MAX_ADDR 0x0000800000000000ull

struct uvm_space {
    uint64_t pml4_phys;
    uint64_t *pml4; /* identity-mapped kernel pointer */
    uint64_t *frames;
    uint32_t frame_count;
    uint32_t frame_cap;
};

int uvm_space_create(struct uvm_space *space);
void uvm_space_destroy(struct uvm_space *space);

/* Map one 4 KiB page (vaddr must be page aligned). */
int uvm_map(struct uvm_space *space, uint64_t vaddr, uint64_t phys, int writable);

/* Allocate a zeroed frame, map it, and return its physical address. */
int uvm_map_alloc(struct uvm_space *space, uint64_t vaddr, int writable,
                  uint64_t *phys_out);

/* Walk the process tables: physical address for a user VA, or 0 if
 * not present/user-accessible (or not writable when for_write). */
uint64_t uvm_translate(struct uvm_space *space, uint64_t vaddr, int for_write);

/* Bounds-checked copies through the user mappings (the kernel never
 * dereferences the user VA directly). Return 0 or -EFAULT. */
int copy_from_user(struct uvm_space *space, void *dst, uint64_t user_src, size_t n);
int copy_to_user(struct uvm_space *space, uint64_t user_dst, const void *src, size_t n);
int copy_cstr_from_user(struct uvm_space *space, char *dst, uint64_t user_src, size_t max);
