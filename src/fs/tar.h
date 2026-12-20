#pragma once
#include <stdint.h>
#include <stddef.h>

/* Minimal POSIX ustar reader shared by the initrd unpacker and lpkg. */

struct tar_entry {
    char path[256];          /* prefix + '/' + name, NUL-terminated */
    uint64_t size;
    const uint8_t *data;      /* payload (size bytes) */
    char type;               /* '0'/'\0' file, '5' dir, ... */
    const uint8_t *header;   /* raw 512-byte header */
};

/* Iterate entries until the end-of-archive marker. The callback
 * returns 0 to continue or non-zero to stop. Returns 0 if the
 * archive was walked to the end marker, -1 on a checksum error. */
typedef int (*tar_cb)(const struct tar_entry *entry, void *ctx);
int tar_scan(const uint8_t *start, const uint8_t *end, tar_cb cb, void *ctx);
