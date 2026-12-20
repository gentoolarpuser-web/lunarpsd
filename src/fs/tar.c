#include "tar.h"
#include "../kernel/string.h"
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

int tar_scan(const uint8_t *start, const uint8_t *end, tar_cb cb, void *ctx)
{
    const uint8_t *p = start;

    while (p + TAR_BLOCK <= end) {
        if (block_is_zero(p))
            break; /* end-of-archive marker */
        if (!checksum_ok(p))
            return -1;

        struct tar_entry entry;
        memset(&entry, 0, sizeof(entry));
        char name[TAR_NAME_LEN + 1];
        char prefix[TAR_PREFIX_LEN + 1];
        copy_field(name, p, TAR_NAME_LEN);
        copy_field(prefix, p + 345, TAR_PREFIX_LEN);
        if (prefix[0] != '\0') {
            size_t pos = strlen(prefix);
            if (pos < sizeof(entry.path) - 1)
                entry.path[pos++] = '/';
            size_t i = 0;
            while (name[i] && pos < sizeof(entry.path) - 1)
                entry.path[pos++] = name[i++];
            entry.path[pos] = '\0';
        } else {
            size_t len = strlen(name);
            if (len >= sizeof(entry.path))
                len = sizeof(entry.path) - 1;
            memcpy(entry.path, name, len);
            entry.path[len] = '\0';
        }

        entry.size = parse_number(p + 124, 12);
        entry.type = (char)p[156];
        entry.header = p;
        entry.data = p + TAR_BLOCK;
        if (entry.data + entry.size > end)
            entry.size = (uint64_t)(end - entry.data);

        int rc = cb(&entry, ctx);
        if (rc != 0)
            return 0;

        uint64_t blocks = (entry.size + TAR_BLOCK - 1) / TAR_BLOCK;
        p += TAR_BLOCK + blocks * TAR_BLOCK;
    }
    return 0;
}
