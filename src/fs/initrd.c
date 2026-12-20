#include "initrd.h"
#include "ramfs.h"
#include "tar.h"
#include "../boot/multiboot2.h"
#include "../drivers/serial.h"
#include "../kernel/string.h"
#include <stddef.h>
#include <stdbool.h>

struct unpack_stats {
    uint32_t entries;
    uint64_t bytes;
};

/* mkdir -p the parent directory of an entry path. */
static void ensure_parent_dir(const char *path)
{
    char buf[256];
    size_t len = 0;
    while (path[len] && len < sizeof(buf) - 1) {
        buf[len] = path[len];
        len++;
    }
    buf[len] = '\0';
    while (len > 1 && buf[len - 1] == '/')
        buf[--len] = '\0';

    char *last = NULL;
    for (size_t i = 0; i < len; i++)
        if (buf[i] == '/')
            last = buf + i;
    if (!last)
        return; /* parent is the starting directory */
    if (last == buf) {
        ramfs_mkdir_p(ramfs_root(), "/");
        return;
    }
    *last = '\0';
    ramfs_mkdir_p(ramfs_root(), buf);
}

static int unpack_entry(const struct tar_entry *entry, void *ctx)
{
    struct unpack_stats *stats = ctx;

    if (entry->type == '5') { /* directory */
        ramfs_mkdir_p(ramfs_root(), entry->path);
        stats->entries++;
    } else if (entry->type == '0' || entry->type == '\0') { /* regular file */
        ensure_parent_dir(entry->path);
        if (ramfs_write(ramfs_root(), entry->path, entry->data,
                        entry->size) == RAMFS_OK) {
            stats->entries++;
            stats->bytes += entry->size;
        } else {
            serial_puts("initrd: could not unpack ");
            serial_puts(entry->path);
            serial_putc('\n');
        }
    }
    /* other types (links etc.) are ignored in 0.2.0 */
    return 0;
}

static bool looks_like_ustar(const uint8_t *start, const uint8_t *end)
{
    if (start + 512 > end)
        return false;
    return memcmp(start + 257, "ustar", 5) == 0;
}

void initrd_load(uint64_t mb2_info_ptr)
{
    const struct mb2_info_header *info =
        (const struct mb2_info_header *)(uintptr_t)mb2_info_ptr;
    uint8_t *p = (uint8_t *)info + sizeof(*info);
    uint8_t *end = (uint8_t *)info + info->total_size;

    while (p + sizeof(struct mb2_tag) <= end) {
        const struct mb2_tag *tag = (const struct mb2_tag *)p;
        if (tag->type == MB2_TAG_MODULE) {
            const struct mb2_tag_module *mod = (const struct mb2_tag_module *)p;
            const uint8_t *start = (const uint8_t *)(uintptr_t)mod->mod_start;
            const uint8_t *mod_end = (const uint8_t *)(uintptr_t)mod->mod_end;
            if (looks_like_ustar(start, mod_end)) {
                serial_puts("initrd: ustar module at ");
                serial_print_hex64(mod->mod_start);
                serial_puts("\n");
                struct unpack_stats stats = {0, 0};
                if (tar_scan(start, mod_end, unpack_entry, &stats) != 0)
                    serial_puts("initrd: tar checksum mismatch\n");
                serial_printf("initrd: unpacked %u entries, %u bytes\n",
                              stats.entries, (unsigned int)stats.bytes);
                return;
            }
        }
        if (tag->type == MB2_TAG_END || tag->size == 0)
            break;
        p += (tag->size + 7u) & ~7u;
    }

    serial_puts("initrd: no ustar module found, starting with empty ramfs\n");
}
