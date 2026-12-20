/* LinuxKPI memory and DMA services, backed by the Vezer heap and PMM.
 * This file intentionally does not include linux/slab.h: its kmalloc()
 * macro would rewrite the kernel kmalloc() call here into recursion. */
#include <linux/types.h>
#include <linux/dma-mapping.h>
#include "../mm/heap.h"
#include "../mm/pmm.h"
#include "../kernel/string.h"

void *lk_kmalloc(size_t size)
{
    return kmalloc(size);
}

void *lk_kzalloc(size_t size)
{
    void *ptr = kmalloc(size);
    if (ptr)
        memset(ptr, 0, size);
    return ptr;
}

void lk_kfree(const void *ptr)
{
    kfree((void *)ptr);
}

void *dma_alloc_coherent(struct device *dev, size_t size,
                        dma_addr_t *dma_handle, gfp_t flag)
{
    (void)dev;
    (void)flag;
    if (size == 0)
        return 0;
    uint32_t frames = (uint32_t)((size + 4095) / 4096);
    uint64_t phys = pmm_alloc_frames(frames);
    if (!phys)
        return 0;
    memset((void *)(uintptr_t)phys, 0, (size_t)frames * 4096);
    if (dma_handle)
        *dma_handle = (dma_addr_t)phys;
    return (void *)(uintptr_t)phys;
}

void dma_free_coherent(struct device *dev, size_t size,
                      void *cpu_addr, dma_addr_t dma_handle)
{
    (void)dev;
    (void)cpu_addr;
    if (size == 0)
        return;
    uint32_t frames = (uint32_t)((size + 4095) / 4096);
    pmm_free_frames((uint64_t)dma_handle, frames);
}
