#include "vmm.h"
#include "pmm.h"
#include "heap.h"
#include "../kernel/string.h"
#include "../kernel/panic.h"

#define PAGE 4096ull
#define PTE_PRESENT 1ull
#define PTE_WRITE 2ull
#define PTE_USER 4ull
#define PTE_HUGE 0x80ull

extern uint8_t __kernel_end[];

static void track_frame(struct uvm_space *space, uint64_t frame)
{
    if (space->frame_count == space->frame_cap) {
        uint32_t new_cap = space->frame_cap ? space->frame_cap * 2 : 64;
        uint64_t *fresh = kmalloc(new_cap * sizeof(uint64_t));
        if (!fresh)
            panic("uvm: out of memory tracking frames");
        if (space->frames) {
            memcpy(fresh, space->frames, space->frame_count * sizeof(uint64_t));
            kfree(space->frames);
        }
        space->frames = fresh;
        space->frame_cap = new_cap;
    }
    space->frames[space->frame_count++] = frame;
}

static uint64_t alloc_table_frame(struct uvm_space *space)
{
    uint64_t frame = pmm_alloc_frame();
    if (!frame)
        return 0;
    memset((void *)(uintptr_t)frame, 0, PAGE);
    track_frame(space, frame);
    return frame;
}

static uint64_t *table_at(uint64_t phys)
{
    return (uint64_t *)(uintptr_t)(phys & ~0xFFFull);
}

int uvm_space_create(struct uvm_space *space)
{
    memset(space, 0, sizeof(*space));

    if ((uintptr_t)__kernel_end > 0x400000u)
        panic("uvm: kernel exceeds the 4 MiB identity region cloned into user PML4");

    uint64_t pml4_phys = alloc_table_frame(space);
    uint64_t pdpt_phys = alloc_table_frame(space);
    uint64_t pd_phys = alloc_table_frame(space);
    if (!pml4_phys || !pdpt_phys || !pd_phys)
        return -1;

    space->pml4_phys = pml4_phys;
    space->pml4 = table_at(pml4_phys);

    uint64_t kernel_cr3;
    __asm__ volatile ("movq %%cr3, %0" : "=r"(kernel_cr3));
    uint64_t *kpml4 = table_at(kernel_cr3);
    uint64_t *kpdpt = table_at(kpml4[0]);
    uint64_t *kpd = table_at(kpdpt[0]);

    uint64_t *pdpt = table_at(pdpt_phys);
    uint64_t *pd = table_at(pd_phys);

    /* Clone the kernel's low identity region (entry code + stacks)
     * as supervisor mappings; user pages live in the same PML4[0]
     * tree but carry the USER bit at the leaf. */
    pd[0] = kpd[0];
    pd[1] = kpd[1];

    pdpt[0] = pd_phys | PTE_PRESENT | PTE_WRITE | PTE_USER;
    space->pml4[0] = pdpt_phys | PTE_PRESENT | PTE_WRITE | PTE_USER;
    return 0;
}

void uvm_space_destroy(struct uvm_space *space)
{
    for (uint32_t i = 0; i < space->frame_count; i++)
        pmm_free_frame(space->frames[i]);
    kfree(space->frames);
    memset(space, 0, sizeof(*space));
}

static uint64_t *walk(struct uvm_space *space, uint64_t vaddr, int create,
                      int *is_huge)
{
    if (is_huge)
        *is_huge = 0;
    uint64_t *pml4e = &space->pml4[(vaddr >> 39) & 0x1FF];
    if (!(*pml4e & PTE_PRESENT)) {
        if (!create)
            return 0;
        uint64_t frame = alloc_table_frame(space);
        if (!frame)
            return 0;
        *pml4e = frame | PTE_PRESENT | PTE_WRITE | PTE_USER;
    }
    uint64_t *pdpte = &table_at(*pml4e)[(vaddr >> 30) & 0x1FF];
    if (!(*pdpte & PTE_PRESENT)) {
        if (!create)
            return 0;
        uint64_t frame = alloc_table_frame(space);
        if (!frame)
            return 0;
        *pdpte = frame | PTE_PRESENT | PTE_WRITE | PTE_USER;
    }
    uint64_t *pde = &table_at(*pdpte)[(vaddr >> 21) & 0x1FF];
    if (*pde & PTE_HUGE) {
        if (is_huge)
            *is_huge = 1;
        return pde;
    }
    if (!(*pde & PTE_PRESENT)) {
        if (!create)
            return 0;
        uint64_t frame = alloc_table_frame(space);
        if (!frame)
            return 0;
        *pde = frame | PTE_PRESENT | PTE_WRITE | PTE_USER;
    }
    return &table_at(*pde)[(vaddr >> 12) & 0x1FF];
}

int uvm_map(struct uvm_space *space, uint64_t vaddr, uint64_t phys, int writable)
{
    if ((vaddr & (PAGE - 1)) || (phys & (PAGE - 1)) ||
        vaddr < USER_MIN_ADDR || vaddr >= USER_MAX_ADDR)
        return -1;

    int is_huge = 0;
    uint64_t *pte = walk(space, vaddr, 1, &is_huge);
    if (!pte)
        return -1;
    if (is_huge) {
        /* The kernel identity region is huge-mapped; never overlay it. */
        if (vaddr < 0x400000ull)
            return -1;
        uint64_t huge_base = vaddr & ~0x1FFFFFull;
        uint64_t pde_value = *pte;
        uint64_t pt_phys = alloc_table_frame(space);
        if (!pt_phys)
            return -1;
        uint64_t *pt = table_at(pt_phys);
        for (uint32_t i = 0; i < 512; i++) {
            uint64_t entry_phys = (pde_value & ~0x1FFFFFull) + (uint64_t)i * PAGE;
            pt[i] = entry_phys | (pde_value & (PTE_WRITE | PTE_PRESENT));
        }
        /* Replace the huge entry with a pointer to the new table. */
        uint64_t *pdpte = &table_at(space->pml4[(huge_base >> 39) & 0x1FF])[(huge_base >> 30) & 0x1FF];
        uint64_t *pde = &table_at(*pdpte)[(huge_base >> 21) & 0x1FF];
        *pde = pt_phys | PTE_PRESENT | PTE_WRITE | PTE_USER;
        pte = &pt[(vaddr >> 12) & 0x1FF];
    }

    *pte = phys | PTE_PRESENT | PTE_USER | (writable ? PTE_WRITE : 0);
    return 0;
}

int uvm_map_alloc(struct uvm_space *space, uint64_t vaddr, int writable,
                  uint64_t *phys_out)
{
    uint64_t frame = pmm_alloc_frame();
    if (!frame)
        return -1;
    memset((void *)(uintptr_t)frame, 0, PAGE);
    track_frame(space, frame);
    if (uvm_map(space, vaddr, frame, writable) != 0)
        return -1;
    if (phys_out)
        *phys_out = frame;
    return 0;
}

uint64_t uvm_translate(struct uvm_space *space, uint64_t vaddr, int for_write)
{
    if (vaddr >= USER_MAX_ADDR)
        return 0;
    int is_huge = 0;
    uint64_t *pte = walk(space, vaddr, 0, &is_huge);
    if (!pte || is_huge)
        return 0;
    uint64_t entry = *pte;
    if (!(entry & PTE_PRESENT) || !(entry & PTE_USER))
        return 0;
    if (for_write && !(entry & PTE_WRITE))
        return 0;
    return (entry & ~0xFFFull) + (vaddr & (PAGE - 1));
}

int copy_from_user(struct uvm_space *space, void *dst, uint64_t user_src, size_t n)
{
    uint8_t *out = dst;
    while (n > 0) {
        uint64_t pa = uvm_translate(space, user_src, 0);
        if (!pa)
            return -1;
        size_t chunk = PAGE - (user_src & (PAGE - 1));
        if (chunk > n)
            chunk = n;
        memcpy(out, (const void *)(uintptr_t)pa, chunk);
        out += chunk;
        user_src += chunk;
        n -= chunk;
    }
    return 0;
}

int copy_to_user(struct uvm_space *space, uint64_t user_dst, const void *src, size_t n)
{
    const uint8_t *in = src;
    while (n > 0) {
        uint64_t pa = uvm_translate(space, user_dst, 1);
        if (!pa)
            return -1;
        size_t chunk = PAGE - (user_dst & (PAGE - 1));
        if (chunk > n)
            chunk = n;
        memcpy((void *)(uintptr_t)pa, in, chunk);
        in += chunk;
        user_dst += chunk;
        n -= chunk;
    }
    return 0;
}

int copy_cstr_from_user(struct uvm_space *space, char *dst, uint64_t user_src, size_t max)
{
    for (size_t i = 0; i < max; i++) {
        char c;
        if (copy_from_user(space, &c, user_src + i, 1) != 0)
            return -1;
        dst[i] = c;
        if (c == '\0')
            return 0;
    }
    dst[max - 1] = '\0';
    return -1;
}
