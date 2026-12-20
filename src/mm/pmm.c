#include "pmm.h"
#include "../boot/multiboot2.h"
#include "../drivers/framebuffer.h"
#include "../kernel/string.h"
#include "../kernel/panic.h"
#include <stddef.h>

#define PAGE_SIZE 4096u
#define PMM_MAX_FRAMES (1u << 20)                 /* 1M frames = 4 GiB */
#define PMM_LIMIT (1ull << 32)                    /* first 4 GiB only */
#define PMM_WORDS (PMM_MAX_FRAMES / 64u)
#define RESERVED_LOW_BYTES (1024u * 1024u)        /* IVT/BIOS area */

extern uint8_t __kernel_start[];
extern uint8_t __kernel_end[];

static uint64_t bitmap[PMM_WORDS]; /* bit 1 = used, 0 = free */
static uint64_t free_frames;
static uint64_t usable_frames;

static int frame_is_used(uint32_t frame)
{
    return (int)((bitmap[frame >> 6] >> (frame & 63u)) & 1ull);
}

static void mark_used(uint32_t frame)
{
    uint64_t mask = 1ull << (frame & 63u);
    if ((bitmap[frame >> 6] & mask) == 0) {
        bitmap[frame >> 6] |= mask;
        free_frames--;
    }
}

static void mark_free(uint32_t frame)
{
    uint64_t mask = 1ull << (frame & 63u);
    if ((bitmap[frame >> 6] & mask) != 0) {
        bitmap[frame >> 6] &= ~mask;
        free_frames++;
        usable_frames++;
    }
}

static void reserve_range(uint64_t addr, uint64_t len)
{
    if (len == 0)
        return;
    uint64_t start = addr & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t end = (addr + len + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (start >= PMM_LIMIT)
        return;
    if (end > PMM_LIMIT)
        end = PMM_LIMIT;
    for (uint64_t a = start; a < end; a += PAGE_SIZE)
        mark_used((uint32_t)(a / PAGE_SIZE));
}

void pmm_init(uint64_t mb2_info_ptr)
{
    memset(bitmap, 0xFF, sizeof(bitmap)); /* everything used initially */
    free_frames = 0;
    usable_frames = 0;

    const struct mb2_info_header *info =
        (const struct mb2_info_header *)(uintptr_t)mb2_info_ptr;
    uint8_t *p = (uint8_t *)info + sizeof(*info);
    uint8_t *end = (uint8_t *)info + info->total_size;
    int saw_map = 0;
    /* Module ranges are applied after the map is processed, so
     * tag order cannot undo the reservation. */
    uint64_t module_ranges[8][2];
    uint32_t module_count = 0;

    while (p + sizeof(struct mb2_tag) <= end) {
        const struct mb2_tag *tag = (const struct mb2_tag *)p;
        if (tag->type == MB2_TAG_MEMORY_MAP) {
            const struct mb2_tag_mmap *mmap = (const struct mb2_tag_mmap *)p;
            if (mmap->entry_size >= sizeof(struct mb2_mmap_entry)) {
                uint32_t count = (mmap->size - sizeof(*mmap)) / mmap->entry_size;
                const uint8_t *entry_ptr = p + sizeof(*mmap);
                for (uint32_t i = 0; i < count; i++) {
                    const struct mb2_mmap_entry *e =
                        (const struct mb2_mmap_entry *)(entry_ptr +
                                                         (size_t)i * mmap->entry_size);
                    if (e->type != 1 || e->len == 0)
                        continue;
                    /* Only whole frames fully inside the region qualify. */
                    uint64_t start = (e->addr + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
                    uint64_t limit = e->addr + e->len;
                    if (start >= PMM_LIMIT)
                        continue;
                    if (limit > PMM_LIMIT)
                        limit = PMM_LIMIT;
                    limit &= ~(uint64_t)(PAGE_SIZE - 1);
                    for (uint64_t a = start; a < limit; a += PAGE_SIZE)
                        mark_free((uint32_t)(a / PAGE_SIZE));
                }
                saw_map = 1;
            }
        } else if (tag->type == MB2_TAG_MODULE) {
            const struct mb2_tag_module *mod = (const struct mb2_tag_module *)p;
            if (mod->mod_end > mod->mod_start && module_count < 8) {
                module_ranges[module_count][0] = mod->mod_start;
                module_ranges[module_count][1] =
                    (uint64_t)(mod->mod_end - mod->mod_start);
                module_count++;
            }
        }
        if (tag->type == MB2_TAG_END || tag->size == 0)
            break;
        p += (tag->size + 7u) & ~7u;
    }

    if (!saw_map)
        panic("PMM: no usable Multiboot2 memory map");

    /* Reservations on top of the usable map. */
    for (uint32_t i = 0; i < module_count; i++)
        reserve_range(module_ranges[i][0], module_ranges[i][1]);
    reserve_range(0, RESERVED_LOW_BYTES);
    reserve_range((uint64_t)(uintptr_t)__kernel_start,
                  (uint64_t)((uintptr_t)__kernel_end - (uintptr_t)__kernel_start));
    reserve_range(mb2_info_ptr, info->total_size);

    const struct framebuffer_info *fb = framebuffer_get();
    if (fb->width > 0)
        reserve_range(fb->addr, (uint64_t)fb->pitch * fb->height);
}

uint64_t pmm_alloc_frame(void)
{
    for (uint32_t w = 0; w < PMM_WORDS; w++) {
        if (bitmap[w] == ~0ull)
            continue;
        for (uint32_t b = 0; b < 64; b++) {
            if ((bitmap[w] & (1ull << b)) == 0) {
                uint32_t frame = w * 64u + b;
                bitmap[w] |= (1ull << b);
                free_frames--;
                return (uint64_t)frame * PAGE_SIZE;
            }
        }
    }
    return 0;
}

uint64_t pmm_alloc_frames(uint32_t count)
{
    if (count == 0 || count > PMM_MAX_FRAMES)
        return 0;

    uint32_t run_start = 0;
    uint32_t run = 0;
    for (uint32_t frame = 0; frame < PMM_MAX_FRAMES; frame++) {
        if (!frame_is_used(frame)) {
            if (run == 0)
                run_start = frame;
            if (++run == count) {
                for (uint32_t f = run_start; f < run_start + count; f++)
                    mark_used(f);
                return (uint64_t)run_start * PAGE_SIZE;
            }
        } else {
            run = 0;
        }
    }
    return 0;
}

static void validate_range(uint64_t addr, uint32_t count, const char *what)
{
    if ((addr & (PAGE_SIZE - 1)) != 0 || addr >= PMM_LIMIT ||
        (uint64_t)count > (PMM_LIMIT - addr) / PAGE_SIZE)
        panic(what);
}

void pmm_free_frame(uint64_t addr)
{
    pmm_free_frames(addr, 1);
}

void pmm_free_frames(uint64_t addr, uint32_t count)
{
    if (count == 0)
        return;
    validate_range(addr, count, "PMM free: misaligned or out-of-range address");
    uint32_t first = (uint32_t)(addr / PAGE_SIZE);
    for (uint32_t f = first; f < first + count; f++) {
        if (!frame_is_used(f))
            panic("PMM free: double free");
    }
    for (uint32_t f = first; f < first + count; f++) {
        bitmap[f >> 6] &= ~(1ull << (f & 63u));
        free_frames++;
    }
}

uint64_t pmm_free_frame_count(void)
{
    return free_frames;
}

uint64_t pmm_usable_frame_count(void)
{
    return usable_frames;
}
