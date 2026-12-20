#include "initrd.h"
#include "ramfs.h"
#include "../boot/multiboot2.h"
#include "../drivers/serial.h"
#include "../kernel/string.h"
#include <stddef.h>
#include <stdbool.h>

#define TAR_BLOCK 512u
#define TAR_NAME_LEN 100u
#define TAR_PREFIX_LEN 155u

static uint64_t parse_number(const uint8_t *field, size_t len)
{
    if (len == 0)
        return 0;
    if (field[0] & 0x80u) { /* base-256 encoding */
        uint64_t value = field[0] & 0x7Fu;
        for (size_t i = 1; i < len; i++)
            value = (value << 8) | field[i];
        return value;
    }
    uint64_t value = 0;
    size_t i = 0;
    while (i < len && (field[i] == ' ' || field[i] == '\0'))
        i++;
    for (; i < len && field[i] >= '0' && field[i] <= '7'; i++)
        value = (value << 3) | (uint64_t)(field[i] - '0');
    return value;
}

static bool block_is_zero(const uint8_t *block)
{
    for (uint32_t i = 0; i < TAR_BLOCK; i++)
        if (block[i] != 0)
            return false;
    return true;
}

static bool checksum_ok(const uint8_t *header)
{
    uint64_t stored = parse_number(header + 148, 8);
    uint64_t sum = 0;
    for (uint32_t i = 0; i < TAR_BLOCK; i++) {
        if (i >= 148 && i < 156)
            sum += ' ';
        else
            sum += header[i];
    }
    return sum == stored;
}

static void copy_field(char *dst, const uint8_t *src, size_t field_len)
{
    size_t i = 0;
    while (i < field_len && src[i] != '\0') {
        dst[i] = (char)src[i];
        i++;
    }
    dst[i] = '\0';
}

/* mkdir -p the parent directory of a tar entry path. */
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

static void unpack_tar(const uint8_t *start, const uint8_t *end)
{
    uint32_t entries = 0;
    uint64_t total_bytes = 0;
    const uint8_t *p = start;

    while (p + TAR_BLOCK <= end) {
        if (block_is_zero(p))
            break; /* end-of-archive marker */
        if (!checksum_ok(p)) {
            serial_puts("initrd: tar checksum mismatch, stopping\n");
            break;
        }

        char name[TAR_NAME_LEN + 1];
        char prefix[TAR_PREFIX_LEN + 1];
        char path[256];
        copy_field(name, p, TAR_NAME_LEN);
        copy_field(prefix, p + 345, TAR_PREFIX_LEN);
        if (prefix[0] != '\0') {
            size_t pos = strlen(prefix);
            if (pos < sizeof(path) - 1)
                path[pos++] = '/';
            size_t i = 0;
            while (name[i] && pos < sizeof(path) - 1)
                path[pos++] = name[i++];
            path[pos] = '\0';
        } else {
            memcpy(path, name, strlen(name) + 1);
        }

        uint64_t size = parse_number(p + 124, 12);
        char type = (char)p[156];
        const uint8_t *data = p + TAR_BLOCK;
        if (data + size > end)
            size = (uint64_t)(end - data);

        if (type == '5') { /* directory */
            ramfs_mkdir_p(ramfs_root(), path);
            entries++;
        } else if (type == '0' || type == '\0') { /* regular file */
            ensure_parent_dir(path);
            if (ramfs_write(ramfs_root(), path, data, size) == RAMFS_OK) {
                entries++;
                total_bytes += size;
            } else {
                serial_puts("initrd: could not unpack ");
                serial_puts(path);
                serial_putc('\n');
            }
        }
        /* other types (links etc.) are ignored in 0.2.0 */

        uint64_t blocks = (size + TAR_BLOCK - 1) / TAR_BLOCK;
        p += TAR_BLOCK + blocks * TAR_BLOCK;
    }

    serial_printf("initrd: unpacked %u entries, %u bytes\n",
                  entries, (unsigned int)total_bytes);
}

static bool looks_like_ustar(const uint8_t *start, const uint8_t *end)
{
    if (start + TAR_BLOCK > end)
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
                unpack_tar(start, mod_end);
                return;
            }
        }
        if (tag->type == MB2_TAG_END || tag->size == 0)
            break;
        p += (tag->size + 7u) & ~7u;
    }

    serial_puts("initrd: no ustar module found, starting with empty ramfs\n");
}
