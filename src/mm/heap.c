#include "heap.h"
#include "pmm.h"
#include "../kernel/panic.h"
#include "../kernel/string.h"
#include <stddef.h>

#define HEAP_FRAMES 4096u
#define HEAP_SIZE ((uint64_t)HEAP_FRAMES * 4096u) /* 16 MiB */
#define HEADER_SIZE 16u
#define MIN_BLOCK_SIZE (HEADER_SIZE + 16u)

struct heap_block {
    uint64_t size;   /* total block bytes, header included */
    uint64_t is_free;
};

static uint8_t *heap_base;
static uint64_t heap_size;

void heap_init(void)
{
    uint64_t base = pmm_alloc_frames(HEAP_FRAMES);
    if (base == 0)
        panic("heap: no contiguous 16 MiB PMM region available");
    heap_base = (uint8_t *)(uintptr_t)base;
    heap_size = HEAP_SIZE;

    struct heap_block *first = (struct heap_block *)heap_base;
    first->size = heap_size;
    first->is_free = 1;
}

static uint64_t align_up(uint64_t value)
{
    return (value + 15u) & ~(uint64_t)15u;
}

static struct heap_block *block_valid(uint8_t *ptr, uint64_t offset)
{
    struct heap_block *block = (struct heap_block *)(ptr + offset);
    if (block->size < MIN_BLOCK_SIZE || (block->size & 15u) != 0 ||
        offset + block->size > heap_size)
        panic("heap: corrupted block header");
    return block;
}

void *kmalloc(size_t size)
{
    if (size == 0)
        size = 16;
    if ((uint64_t)size > heap_size)
        return NULL;
    uint64_t need = HEADER_SIZE + align_up((uint64_t)size);

    uint64_t offset = 0;
    while (offset < heap_size) {
        struct heap_block *block = block_valid(heap_base, offset);
        if (block->is_free && block->size >= need) {
            uint64_t remainder = block->size - need;
            if (remainder >= MIN_BLOCK_SIZE) {
                struct heap_block *next =
                    (struct heap_block *)(heap_base + offset + need);
                next->size = remainder;
                next->is_free = 1;
                block->size = need;
            }
            block->is_free = 0;
            return heap_base + offset + HEADER_SIZE;
        }
        offset += block->size;
    }
    return NULL;
}

void kfree(void *ptr)
{
    if (ptr == NULL)
        return;

    uint8_t *payload = (uint8_t *)ptr;
    if (payload < heap_base + HEADER_SIZE ||
        payload >= heap_base + heap_size ||
        (((uintptr_t)payload - (uintptr_t)heap_base) & 15u) != 0)
        panic("kfree: pointer outside heap or misaligned");

    uint64_t target_offset = (uint64_t)(payload - heap_base) - HEADER_SIZE;
    struct heap_block *target = NULL;
    struct heap_block *prev = NULL;
    uint64_t offset = 0;
    while (offset < heap_size) {
        struct heap_block *block = block_valid(heap_base, offset);
        if (offset == target_offset) {
            target = block;
            break;
        }
        prev = block;
        offset += block->size;
    }
    if (target == NULL)
        panic("kfree: pointer is not a heap block payload");
    if (target->is_free)
        panic("kfree: double free");

    target->is_free = 1;

    uint64_t next_offset = target_offset + target->size;
    if (next_offset < heap_size) {
        struct heap_block *next = block_valid(heap_base, next_offset);
        if (next->is_free)
            target->size += next->size;
    }
    if (prev != NULL && prev->is_free)
        prev->size += target->size;
}

uint64_t heap_total_memory(void)
{
    return heap_size;
}

uint64_t heap_free_memory(void)
{
    uint64_t total = 0;
    uint64_t offset = 0;
    while (offset < heap_size) {
        struct heap_block *block = block_valid(heap_base, offset);
        if (block->is_free)
            total += block->size - HEADER_SIZE;
        offset += block->size;
    }
    return total;
}
