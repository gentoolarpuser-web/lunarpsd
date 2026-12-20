#pragma once
#include <stdint.h>

#define MB2_MAGIC 0x36d76289u
#define MB2_HEADER_MAGIC 0xe85250d6u

#define MB2_TAG_END 0u
#define MB2_TAG_MODULE 3u
/* Boot-information tag types. Note: 5 in the *header* is the
 * framebuffer request; in the *boot information* the framebuffer
 * info tag is 8, and 5 is the boot-device tag. */
#define MB2_TAG_FRAMEBUFFER 8u
#define MB2_TAG_MEMORY_MAP 6u

struct mb2_tag {
    uint32_t type;
    uint32_t size;
};

struct mb2_tag_framebuffer {
    uint32_t type;
    uint32_t size;
    uint64_t framebuffer_addr;
    uint32_t framebuffer_pitch;
    uint32_t framebuffer_width;
    uint32_t framebuffer_height;
    uint8_t framebuffer_bpp;
    uint8_t framebuffer_type; /* 1 = RGB */
    uint8_t reserved;
    /* Colour layout follows for RGB; not needed by the M1 driver. */
} __attribute__((packed));

struct mb2_tag_module {
    uint32_t type;
    uint32_t size;
    uint32_t mod_start;
    uint32_t mod_end;
    /* char cmdline[] follows */
} __attribute__((packed));

struct mb2_tag_mmap {
    uint32_t type;
    uint32_t size;
    uint32_t entry_size;
    uint32_t entry_version;
} __attribute__((packed));

/* One memory-map entry; stride is the tag's entry_size, which may
 * be larger than this struct. type: 1 usable, 2 reserved,
 * 3 ACPI reclaimable, 4 ACPI NVS, 5 defective RAM. */
struct mb2_mmap_entry {
    uint64_t addr;
    uint64_t len;
    uint32_t type;
    uint32_t reserved;
} __attribute__((packed));

/* Whole Boot Information tag header (followed by aligned tags). */
struct mb2_info_header {
    uint32_t total_size;
    uint32_t reserved;
};
