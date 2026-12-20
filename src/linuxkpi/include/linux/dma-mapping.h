#pragma once
#include <linux/types.h>
#include <linux/device.h>

#define DMA_BIDIRECTIONAL 0
#define DMA_TO_DEVICE 1
#define DMA_FROM_DEVICE 2
#define DMA_NONE 3

/* Physically contiguous, 4 KiB-aligned frames from the PMM. The
 * "DMA address" is the physical address (the kernel identity-maps
 * all of low memory, so cpu_addr == phys onVezer). */
void *dma_alloc_coherent(struct device *dev, size_t size,
                        dma_addr_t *dma_handle, gfp_t flag);
void dma_free_coherent(struct device *dev, size_t size,
                      void *cpu_addr, dma_addr_t dma_handle);

static inline dma_addr_t dma_map_single(struct device *dev, void *ptr,
                                       size_t size, int direction)
{
    (void)dev;
    (void)size;
    (void)direction;
    return (dma_addr_t)(unsigned long)ptr;
}

static inline void dma_unmap_single(struct device *dev, dma_addr_t addr,
                                   size_t size, int direction)
{
    (void)dev;
    (void)addr;
    (void)size;
    (void)direction;
}

static inline void dma_sync_single_for_device(struct device *dev,
                                             dma_addr_t addr, size_t size,
                                             int direction)
{
    (void)dev;
    (void)addr;
    (void)size;
    (void)direction;
}
