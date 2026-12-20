#include "ramfs.h"
#include "../mm/heap.h"
#include "../kernel/string.h"
#include <stddef.h>

#define MAX_COMPONENT 128u
#define MAX_PATH 256u

static struct ramfs_node *root_node;

static char *heap_strdup(const char *s)
{
    size_t len = strlen(s);
    char *copy = kmalloc(len + 1);
    if (!copy)
        return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

static struct ramfs_node *node_new(const char *name, ramfs_type_t type,
                                   struct ramfs_node *parent)
{
    struct ramfs_node *node = kmalloc(sizeof(*node));
    if (!node)
        return NULL;
    memset(node, 0, sizeof(*node));
    node->name = heap_strdup(name);
    if (!node->name) {
        kfree(node);
        return NULL;
    }
    node->type = type;
    node->parent = parent;
    if (parent) {
        if (!parent->first_child) {
            parent->first_child = node;
        } else {
            struct ramfs_node *sibling = parent->first_child;
            while (sibling->next_sibling)
                sibling = sibling->next_sibling;
            sibling->next_sibling = node;
        }
    }
    return node;
}

static void node_free_shallow(struct ramfs_node *node)
{
    kfree(node->name);
    kfree(node->data);
    kfree(node);
}

static struct ramfs_node *find_child(struct ramfs_node *dir, const char *name)
{
    if (!dir || dir->type != RAMFS_DIR)
        return NULL;
    for (struct ramfs_node *child = dir->first_child; child; child = child->next_sibling)
        if (strcmp(child->name, name) == 0)
            return child;
    return NULL;
}

void ramfs_init(void)
{
    if (root_node)
        return;
    root_node = node_new("", RAMFS_DIR, NULL);
}

struct ramfs_node *ramfs_root(void)
{
    return root_node;
}

bool ramfs_is_dir(const struct ramfs_node *node)
{
    return node && node->type == RAMFS_DIR;
}

bool ramfs_is_file(const struct ramfs_node *node)
{
    return node && node->type == RAMFS_FILE;
}

struct ramfs_node *ramfs_resolve(struct ramfs_node *cwd, const char *path)
{
    if (!root_node || !path)
        return NULL;
    struct ramfs_node *cur = (path[0] == '/') ? root_node
                                              : (cwd ? cwd : root_node);
    const char *p = path;

    while (*p) {
        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        char comp[MAX_COMPONENT];
        uint32_t n = 0;
        while (p[n] && p[n] != '/') {
            if (n >= MAX_COMPONENT - 1)
                return NULL;
            comp[n] = p[n];
            n++;
        }
        comp[n] = '\0';
        p += n;

        if (strcmp(comp, ".") == 0)
            continue;
        if (strcmp(comp, "..") == 0) {
            if (cur->parent)
                cur = cur->parent;
            continue;
        }
        cur = find_child(cur, comp);
        if (!cur)
            return NULL;
    }
    return cur;
}

int ramfs_canonical(struct ramfs_node *node, char *buf, size_t buf_size)
{
    if (!node || !buf || buf_size < 2)
        return RAMFS_EINVAL;

    struct ramfs_node *chain[64];
    uint32_t depth = 0;
    for (struct ramfs_node *n = node; n && n != root_node; n = n->parent) {
        if (depth >= 64)
            return RAMFS_EINVAL;
        chain[depth++] = n;
    }

    size_t pos = 0;
    if (depth == 0) {
        buf[0] = '/';
        buf[1] = '\0';
        return RAMFS_OK;
    }
    for (int i = (int)depth - 1; i >= 0; i--) {
        size_t len = strlen(chain[i]->name);
        if (pos + 1 + len >= buf_size)
            return RAMFS_EINVAL;
        buf[pos++] = '/';
        memcpy(buf + pos, chain[i]->name, len);
        pos += len;
    }
    buf[pos] = '\0';
    return RAMFS_OK;
}

/* Split path into a resolved parent directory and a final component. */
static int resolve_parent(struct ramfs_node *cwd, const char *path,
                          struct ramfs_node **parent_out,
                          char *name_out, size_t name_size)
{
    char buf[MAX_PATH];
    size_t len = 0;
    while (path[len] && len < MAX_PATH - 1) {
        buf[len] = path[len];
        len++;
    }
    if (path[len] != '\0')
        return RAMFS_EINVAL;
    buf[len] = '\0';
    while (len > 1 && buf[len - 1] == '/')
        buf[--len] = '\0';

    char *last = NULL;
    for (size_t i = 0; i < len; i++)
        if (buf[i] == '/')
            last = buf + i;

    const char *name;
    struct ramfs_node *parent;
    if (!last) {
        parent = cwd ? cwd : root_node;
        name = buf;
    } else if (last == buf) { /* "/file" */
        parent = root_node;
        name = buf + 1;
    } else {
        *last = '\0';
        parent = ramfs_resolve(cwd, buf);
        name = last + 1;
    }

    if (!parent)
        return RAMFS_ENOENT;
    if (parent->type != RAMFS_DIR)
        return RAMFS_ENOTDIR;
    if (name[0] == '\0' || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return RAMFS_EINVAL;
    if (strlen(name) >= name_size)
        return RAMFS_EINVAL;

    memcpy(name_out, name, strlen(name) + 1);
    *parent_out = parent;
    return RAMFS_OK;
}

int ramfs_write_node(struct ramfs_node *node, const void *data, uint64_t size)
{
    if (!node)
        return RAMFS_EINVAL;
    if (node->type == RAMFS_DIR)
        return RAMFS_EISDIR;
    if (size == 0) {
        kfree(node->data);
        node->data = NULL;
        node->size = 0;
        node->capacity = 0;
        return RAMFS_OK;
    }
    uint8_t *fresh = kmalloc((size_t)size);
    if (!fresh)
        return RAMFS_ENOMEM;
    memcpy(fresh, data, (size_t)size);
    kfree(node->data);
    node->data = fresh;
    node->size = size;
    node->capacity = size;
    return RAMFS_OK;
}

int ramfs_write_at(struct ramfs_node *node, uint64_t offset,
                   const void *data, uint64_t len)
{
    if (!node)
        return RAMFS_EINVAL;
    if (node->type == RAMFS_DIR)
        return RAMFS_EISDIR;
    if (len == 0)
        return RAMFS_OK;

    uint64_t need = offset + len;
    if (need > node->capacity) {
        uint64_t new_cap = node->capacity ? node->capacity : 64;
        while (new_cap < need)
            new_cap *= 2;
        uint8_t *fresh = kmalloc((size_t)new_cap);
        if (!fresh)
            return RAMFS_ENOMEM;
        memset(fresh, 0, (size_t)new_cap);
        if (node->data)
            memcpy(fresh, node->data, (size_t)node->size);
        kfree(node->data);
        node->data = fresh;
        node->capacity = new_cap;
    }
    memcpy(node->data + offset, data, (size_t)len);
    if (need > node->size)
        node->size = need;
    return RAMFS_OK;
}

int ramfs_create_file(struct ramfs_node *cwd, const char *path,
                      struct ramfs_node **out)
{
    if (!path || path[0] == '\0')
        return RAMFS_EINVAL;

    struct ramfs_node *existing = ramfs_resolve(cwd, path);
    if (existing) {
        if (existing->type == RAMFS_DIR)
            return RAMFS_EISDIR;
        if (out)
            *out = existing;
        return RAMFS_OK;
    }

    struct ramfs_node *parent;
    char name[MAX_COMPONENT];
    int rc = resolve_parent(cwd, path, &parent, name, sizeof(name));
    if (rc != RAMFS_OK)
        return rc;

    struct ramfs_node *node = node_new(name, RAMFS_FILE, parent);
    if (!node)
        return RAMFS_ENOMEM;
    if (out)
        *out = node;
    return RAMFS_OK;
}

int ramfs_mkdir(struct ramfs_node *cwd, const char *path)
{
    if (!path || path[0] == '\0')
        return RAMFS_EINVAL;
    if (ramfs_resolve(cwd, path))
        return RAMFS_EEXIST;

    struct ramfs_node *parent;
    char name[MAX_COMPONENT];
    int rc = resolve_parent(cwd, path, &parent, name, sizeof(name));
    if (rc != RAMFS_OK)
        return rc;

    return node_new(name, RAMFS_DIR, parent) ? RAMFS_OK : RAMFS_ENOMEM;
}

int ramfs_mkdir_p(struct ramfs_node *cwd, const char *path)
{
    if (!path || path[0] == '\0')
        return RAMFS_EINVAL;

    struct ramfs_node *existing = ramfs_resolve(cwd, path);
    if (existing)
        return existing->type == RAMFS_DIR ? RAMFS_OK : RAMFS_ENOTDIR;

    struct ramfs_node *cur = (path[0] == '/') ? root_node
                                              : (cwd ? cwd : root_node);
    const char *p = path;
    while (*p) {
        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        char comp[MAX_COMPONENT];
        uint32_t n = 0;
        while (p[n] && p[n] != '/') {
            if (n >= MAX_COMPONENT - 1)
                return RAMFS_EINVAL;
            comp[n] = p[n];
            n++;
        }
        comp[n] = '\0';
        p += n;

        if (strcmp(comp, ".") == 0)
            continue;
        if (strcmp(comp, "..") == 0) {
            if (cur->parent)
                cur = cur->parent;
            continue;
        }
        struct ramfs_node *child = find_child(cur, comp);
        if (child) {
            if (child->type != RAMFS_DIR)
                return RAMFS_ENOTDIR;
            cur = child;
        } else {
            cur = node_new(comp, RAMFS_DIR, cur);
            if (!cur)
                return RAMFS_ENOMEM;
        }
    }
    return RAMFS_OK;
}

int ramfs_write(struct ramfs_node *cwd, const char *path,
                const void *data, uint64_t size)
{
    struct ramfs_node *node;
    int rc = ramfs_create_file(cwd, path, &node);
    if (rc != RAMFS_OK)
        return rc;
    return ramfs_write_node(node, data, size);
}

int ramfs_delete(struct ramfs_node *cwd, const char *path)
{
    struct ramfs_node *node = ramfs_resolve(cwd, path);
    if (!node)
        return RAMFS_ENOENT;
    if (node == root_node)
        return RAMFS_EINVAL;
    if (node->type == RAMFS_DIR && node->first_child)
        return RAMFS_ENOTEMPTY;

    struct ramfs_node *parent = node->parent;
    if (parent) {
        if (parent->first_child == node) {
            parent->first_child = node->next_sibling;
        } else {
            struct ramfs_node *sibling = parent->first_child;
            while (sibling && sibling->next_sibling != node)
                sibling = sibling->next_sibling;
            if (sibling)
                sibling->next_sibling = node->next_sibling;
        }
    }
    node_free_shallow(node);
    return RAMFS_OK;
}

void ramfs_list(struct ramfs_node *dir, ramfs_list_cb cb, void *ctx)
{
    if (!dir || dir->type != RAMFS_DIR)
        return;
    for (struct ramfs_node *child = dir->first_child; child; child = child->next_sibling)
        cb(child, ctx);
}
