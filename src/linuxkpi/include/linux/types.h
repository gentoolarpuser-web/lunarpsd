#pragma once
/* Minimal Linux kernel type vocabulary for the LunarPSD LinuxKPI. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

typedef uint8_t __u8;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef uint64_t __u64;
typedef uint16_t __le16;
typedef uint16_t __be16;
typedef uint32_t __le32;
typedef uint32_t __be32;
typedef uint64_t __le64;
typedef uint64_t __be64;

typedef unsigned long dma_addr_t;
typedef unsigned int gfp_t;
typedef long long loff_t;
typedef unsigned long phys_addr_t;
typedef unsigned long resource_size_t;
typedef u16 pci_channel_state_t;

#define __iomem
#define __user
#define __force
#define __packed __attribute__((packed))
#define __init
#define __exit
#define __maybe_unused __attribute__((unused))
#define __always_inline inline __attribute__((always_inline))

#define likely(x) (x)
#define unlikely(x) (x)

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#ifndef NULL
#define NULL ((void *)0)
#endif

#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define clamp_val(v, lo, hi) (min(max((v), (lo)), (hi)))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))

#define EXPORT_SYMBOL(x)
#define EXPORT_SYMBOL_GPL(x)
#define MODULE_LICENSE(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_DEVICE_TABLE(a, b)
#define THIS_MODULE ((void *)0)

#define GFP_KERNEL 0u
#define GFP_ATOMIC 0u
#define GFP_DMA 1u

#define KBUILD_MODNAME "vezer"
