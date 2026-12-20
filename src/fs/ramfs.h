#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define RAMFS_OK        0
#define RAMFS_ENOENT   -1
#define RAMFS_EEXIST   -2
#define RAMFS_ENOTDIR  -3
#define RAMFS_EISDIR   -4
#define RAMFS_ENOTEMPTY -5
#define RAMFS_EINVAL   -6
#define RAMFS_ENOMEM   -7

typedef enum {
    RAMFS_FILE,
    RAMFS_DIR,
} ramfs_type_t;

struct ramfs_node {
    char *name;                 /* heap-owned, no slashes */
    ramfs_type_t type;
    struct ramfs_node *parent;
    struct ramfs_node *first_child;
    struct ramfs_node *next_sibling;
    uint8_t *data;              /* files only, heap-owned */
    uint64_t size;
    uint64_t capacity;
};

typedef void (*ramfs_list_cb)(struct ramfs_node *node, void *ctx);

void ramfs_init(void);
struct ramfs_node *ramfs_root(void);
bool ramfs_is_dir(const struct ramfs_node *node);
bool ramfs_is_file(const struct ramfs_node *node);

/* Resolve a path (absolute from root, else relative to cwd).
 * Handles ".", "..", duplicate and trailing slashes. */
struct ramfs_node *ramfs_resolve(struct ramfs_node *cwd, const char *path);

/* Absolute canonical path of a node into buf. 0 on success. */
int ramfs_canonical(struct ramfs_node *node, char *buf, size_t buf_size);

/* Create a file (existing file is returned as OK), mk dirs. */
int ramfs_create_file(struct ramfs_node *cwd, const char *path,
                      struct ramfs_node **out);
int ramfs_mkdir(struct ramfs_node *cwd, const char *path);
int ramfs_mkdir_p(struct ramfs_node *cwd, const char *path);

/* Replace a file's whole contents (creating it if needed). */
int ramfs_write(struct ramfs_node *cwd, const char *path,
                const void *data, uint64_t size);
int ramfs_write_node(struct ramfs_node *node, const void *data, uint64_t size);

/* Write at an offset, growing the file (gap bytes are zeroed).
 * Used by the Linux-compat write() syscall on file descriptors. */
int ramfs_write_at(struct ramfs_node *node, uint64_t offset,
                   const void *data, uint64_t len);

/* Delete a file or an empty directory. */
int ramfs_delete(struct ramfs_node *cwd, const char *path);

void ramfs_list(struct ramfs_node *dir, ramfs_list_cb cb, void *ctx);
