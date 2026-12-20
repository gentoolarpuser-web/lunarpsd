#pragma once
#include <linux/types.h>

/* Backed by the Vezer kernel heap (kmalloc/kfree). The lk_ names keep
 * the Linux API from colliding with the kernel's own heap functions in
 * the translation unit that implements them. */
void *lk_kmalloc(size_t size);
void *lk_kzalloc(size_t size);
void lk_kfree(const void *ptr);

#define kmalloc(size, flags) lk_kmalloc(size)
#define kzalloc(size, flags) lk_kzalloc(size)
#define kcalloc(n, size, flags) lk_kzalloc((n) * (size))
#define kmalloc_array(n, size, flags) lk_kmalloc((n) * (size))
#define kfree(ptr) lk_kfree(ptr)
#define vmalloc(size) lk_kmalloc(size) /* no separate vmalloc space */
#define vzalloc(size) lk_kzalloc(size)
#define vfree(ptr) lk_kfree(ptr)
#define kvzalloc(size, flags) lk_kzalloc(size)
#define kvfree(ptr) lk_kfree(ptr)

struct kmem_cache {
    size_t size;
};

struct kmem_cache *kmem_cache_create(const char *name, size_t size,
                                     size_t align, unsigned long flags,
                                     void (*ctor)(void *));
void *kmem_cache_alloc(struct kmem_cache *cache, gfp_t flags);
void kmem_cache_free(struct kmem_cache *cache, void *obj);
void kmem_cache_destroy(struct kmem_cache *cache);
