#include "lpkg.h"
#include "shell.h"
#include "string.h"
#include "../fs/ramfs.h"
#include "../fs/tar.h"

#define INDEX_PATH "/var/repo/INDEX"
#define REPO_DIR "/var/repo/pkgs"
#define DB_DIR "/var/db/lpkg"
#define DB_FILE "/var/db/lpkg/installed.db"
#define MANIFEST_DIR "/var/db/lpkg/files"
#define MAX_DEPTH 8

struct repo_pkg {
    char name[64];
    char version[16];
    char category[24];
    char depends[128];
    char description[96];
};

static char index_buf[32768];
static int index_len = -1;

static int read_ramfs_file(const char *path, char *buf, int max)
{
    struct ramfs_node *node = ramfs_resolve(ramfs_root(), path);
    if (!node || !ramfs_is_file(node))
        return -1;
    int len = (int)(node->size < (uint64_t)(max - 1) ? node->size : (uint64_t)(max - 1));
    memcpy(buf, node->data, (size_t)len);
    buf[len] = '\0';
    return len;
}

static int write_ramfs_file(const char *path, const void *data, uint64_t len)
{
    char dir[192];
    size_t i = strlen(path);
    while (i > 0 && path[i - 1] != '/')
        i--;
    if (i > 1 && i - 1 < sizeof(dir)) {
        memcpy(dir, path, i - 1);
        dir[i - 1] = '\0';
        ramfs_mkdir_p(ramfs_root(), dir);
    }
    return ramfs_write(ramfs_root(), path, data, len);
}

static int load_index(void)
{
    if (index_len >= 0)
        return index_len;
    index_len = read_ramfs_file(INDEX_PATH, index_buf, sizeof(index_buf));
    if (index_len < 0)
        index_len = 0;
    return index_len;
}

/* Parse one INDEX line: name|version|category|depends|description */
static int parse_index_line(const char *line, struct repo_pkg *pkg)
{
    const char *fields[5];
    int n = 0;
    const char *p = line;
    fields[n++] = p;
    while (*p && n < 5) {
        if (*p == '|')
            fields[n++] = p + 1;
        p++;
    }
    if (n < 5)
        return -1;

    struct { char *dst; size_t size; } dest[5] = {
        {pkg->name, sizeof(pkg->name)},
        {pkg->version, sizeof(pkg->version)},
        {pkg->category, sizeof(pkg->category)},
        {pkg->depends, sizeof(pkg->depends)},
        {pkg->description, sizeof(pkg->description)},
    };
    for (int i = 0; i < 5; i++) {
        const char *start = fields[i];
        const char *end = start;
        if (i < 4) {
            while (*end && *end != '|')
                end++;
        } else {
            while (*end && *end != '\n')
                end++;
        }
        size_t len = (size_t)(end - start);
        if (len > dest[i].size - 1)
            len = dest[i].size - 1;
        memcpy(dest[i].dst, start, len);
        dest[i].dst[len] = '\0';
    }
    return 0;
}

typedef int (*index_cb)(const struct repo_pkg *pkg, void *ctx);

static int index_foreach(index_cb cb, void *ctx)
{
    if (load_index() == 0)
        return 0;
    int seen = 0;
    char *p = index_buf;
    while (*p) {
        char *end = p;
        while (*end && *end != '\n')
            end++;
        char saved = *end;
        *end = '\0';
        struct repo_pkg pkg;
        if (parse_index_line(p, &pkg) == 0) {
            seen++;
            if (cb(&pkg, ctx) != 0) {
                *end = saved; /* never leave the line terminator clobbered */
                return seen;
            }
        }
        *end = saved;
        p = (*end) ? end + 1 : end;
    }
    return seen;
}

struct find_ctx {
    const char *name;
    struct repo_pkg *out;
    int found;
};

static int find_pkg_cb(const struct repo_pkg *pkg, void *ctx)
{
    struct find_ctx *fc = ctx;
    if (strcmp(pkg->name, fc->name) == 0) {
        *fc->out = *pkg;
        fc->found = 1;
        return 1;
    }
    return 0;
}

static int find_pkg(const char *name, struct repo_pkg *out)
{
    memset(out, 0, sizeof(*out));
    struct find_ctx fc = {name, out, 0};
    index_foreach(find_pkg_cb, &fc);
    return fc.found;
}

static int installed_contains(const char *name)
{
    static char db[4096];
    int len = read_ramfs_file(DB_FILE, db, sizeof(db));
    size_t name_len = strlen(name);
    int pos = 0;
    while (pos < len) {
        int end = pos;
        while (end < len && db[end] != '\n')
            end++;
        if ((size_t)(end - pos) > name_len &&
            memcmp(db + pos, name, name_len) == 0 && db[pos + name_len] == '|')
            return 1;
        pos = end + 1;
    }
    return 0;
}

static int append_or_replace_db(const char *name, const char *version,
                                const char *category, int remove)
{
    static char db[4096];
    static char out[4096];
    int len = read_ramfs_file(DB_FILE, db, sizeof(db));
    if (len < 0)
        len = 0;
    size_t name_len = strlen(name);
    int out_len = 0;
    int pos = 0;
    while (pos < len) {
        int end = pos;
        while (end < len && db[end] != '\n')
            end++;
        int is_target = (size_t)(end - pos) > name_len &&
                        memcmp(db + pos, name, name_len) == 0 &&
                        db[pos + name_len] == '|';
        if (!is_target && out_len + (end - pos) + 1 < (int)sizeof(out)) {
            memcpy(out + out_len, db + pos, (size_t)(end - pos));
            out_len += end - pos;
            out[out_len++] = '\n';
        }
        pos = end + 1;
    }
    if (!remove) {
        size_t vlen = strlen(version), clen = strlen(category);
        if (out_len + (int)(name_len + vlen + clen) + 4 < (int)sizeof(out)) {
            int w = out_len; /* append after the surviving entries */
            memcpy(out + w, name, name_len); w += (int)name_len;
            out[w++] = '|';
            memcpy(out + w, version, vlen); w += (int)vlen;
            out[w++] = '|';
            memcpy(out + w, category, clen); w += (int)clen;
            out[w++] = '\n';
            out_len = w;
        }
    }
    if (write_ramfs_file(DB_FILE, out, (uint64_t)out_len) != RAMFS_OK)
        return -1;
    return 0;
}

static int strncmp_ci(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y)
            return (unsigned char)x - (unsigned char)y;
        if (!y)
            return 0; /* needle exhausted: prefix match */
    }
    return 0;
}

static void manifest_path(const char *name, char *buf, size_t size)
{
    size_t pos = 0;
    const char *prefix = MANIFEST_DIR "/";
    while (*prefix && pos + 1 < size)
        buf[pos++] = *prefix++;
    for (const char *s = name; *s && pos + 1 < size; s++)
        buf[pos++] = *s;
    const char *suffix = ".list";
    while (*suffix && pos + 1 < size)
        buf[pos++] = *suffix++;
    buf[pos] = '\0';
}

struct extract_ctx {
    char manifest[3072];
    uint32_t manifest_len;
    uint32_t files;
};

static int extract_entry(const struct tar_entry *entry, void *ctx)
{
    struct extract_ctx *ex = ctx;
    if (strcmp(entry->path, "PKGINFO") == 0)
        return 0;
    if (entry->type == '5') {
        ramfs_mkdir_p(ramfs_root(), entry->path);
        return 0;
    }
    if (entry->type != '0' && entry->type != '\0')
        return 0;

    char abs[256];
    size_t len = strlen(entry->path);
    if (len + 2 >= sizeof(abs))
        return 0;
    abs[0] = '/';
    memcpy(abs + 1, entry->path, len + 1);

    if (write_ramfs_file(abs, entry->data, entry->size) != RAMFS_OK) {
        shell_print("lpkg: out of memory writing ");
        shell_println(abs);
        return 0;
    }
    ex->files++;
    size_t alen = strlen(abs);
    if (ex->manifest_len + alen + 2 < sizeof(ex->manifest)) {
        memcpy(ex->manifest + ex->manifest_len, abs, alen);
        ex->manifest_len += (uint32_t)alen;
        ex->manifest[ex->manifest_len++] = '\n';
    }
    return 0;
}

static int install_one(const char *name, int depth)
{
    if (depth > MAX_DEPTH) {
        shell_println("lpkg: dependency too deep (cycle?)");
        return -1;
    }
    struct repo_pkg pkg;
    if (!find_pkg(name, &pkg)) {
        shell_print("lpkg: package not found: ");
        shell_println(name);
        return -1;
    }
    if (installed_contains(name)) {
        shell_print("lpkg: ");
        shell_print(name);
        shell_println(" is already installed");
        return 0;
    }

    /* Dependencies first. */
    if (pkg.depends[0] && strcmp(pkg.depends, "-") != 0 &&
        strcmp(pkg.depends, "none") != 0) {
        char deps[128];
        memcpy(deps, pkg.depends, sizeof(deps));
        char *p = deps;
        while (*p) {
            char *end = p;
            while (*end && *end != ',')
                end++;
            char saved = *end;
            *end = '\0';
            if (*p) {
                shell_print("lpkg: resolving dependency ");
                shell_println(p);
                if (install_one(p, depth + 1) < 0) {
                    *end = saved;
                    return -1;
                }
            }
            *end = saved;
            p = saved ? end + 1 : end;
        }
    }

    /* Locate the .lpkg archive in ramfs. */
    char path[160];
    size_t pos = 0;
    const char *dir = REPO_DIR "/";
    while (*dir && pos + 1 < sizeof(path))
        path[pos++] = *dir++;
    for (const char *s = name; *s && pos + 1 < sizeof(path); s++)
        path[pos++] = *s;
    const char *suffix = ".lpkg";
    while (*suffix && pos + 1 < sizeof(path))
        path[pos++] = *suffix++;
    path[pos] = '\0';

    struct ramfs_node *archive = ramfs_resolve(ramfs_root(), path);
    if (!archive || !ramfs_is_file(archive)) {
        shell_print("lpkg: archive missing: ");
        shell_println(path);
        return -1;
    }

    struct extract_ctx ex;
    memset(&ex, 0, sizeof(ex));
    if (tar_scan(archive->data, archive->data + archive->size,
                 extract_entry, &ex) != 0) {
        shell_println("lpkg: bad archive (checksum)");
        return -1;
    }

    char manifest[96];
    manifest_path(name, manifest, sizeof(manifest));
    write_ramfs_file(manifest, ex.manifest, ex.manifest_len);
    append_or_replace_db(pkg.name, pkg.version, pkg.category, 0);

    shell_print("lpkg: installed ");
    shell_print(name);
    shell_print(" (");
    shell_print_dec(ex.files);
    shell_println(" files)");
    return 0;
}

static int remove_one(const char *name)
{
    if (!installed_contains(name)) {
        shell_print("lpkg: not installed: ");
        shell_println(name);
        return -1;
    }
    char manifest[96];
    manifest_path(name, manifest, sizeof(manifest));
    static char list[3072];
    int len = read_ramfs_file(manifest, list, sizeof(list));
    int removed = 0;
    if (len > 0) {
        int pos = 0;
        while (pos < len) {
            int end = pos;
            while (end < len && list[end] != '\n')
                end++;
            char saved = list[end];
            list[end] = '\0';
            if (list[pos] && ramfs_delete(ramfs_root(), list + pos) == RAMFS_OK)
                removed++;
            list[end] = saved;
            pos = end + 1;
        }
    }
    ramfs_delete(ramfs_root(), manifest);
    append_or_replace_db(name, "", "", 1);

    shell_print("lpkg: removed ");
    shell_print(name);
    shell_print(" (");
    shell_print_dec((uint64_t)removed);
    shell_println(" files)");
    return 0;
}

/* --- shell subcommands --- */

struct list_ctx {
    uint32_t shown;
};

static int list_cb(const struct repo_pkg *pkg, void *ctx)
{
    struct list_ctx *lc = ctx;
    shell_print(pkg->name);
    shell_print("  ");
    shell_print(pkg->category);
    if (installed_contains(pkg->name))
        shell_print("  [installed]");
    shell_println("");
    lc->shown++;
    return 0;
}

static void lower_copy(char *dst, const char *src, size_t size)
{
    size_t i = 0;
    for (; src[i] && i + 1 < size; i++)
        dst[i] = (src[i] >= 'A' && src[i] <= 'Z') ? (char)(src[i] + 32) : src[i];
    dst[i] = '\0';
}

static int contains_ci(const char *haystack, const char *needle)
{
    char h[128], n[64];
    lower_copy(h, haystack, sizeof(h));
    lower_copy(n, needle, sizeof(n));
    size_t nlen = strlen(n);
    for (int i = 0; h[i]; i++)
        if (strncmp_ci(h + i, n, nlen) == 0)
            return 1;
    return 0;
}

struct search_ctx {
    const char *query;
    uint32_t matches;
};

static int search_cb(const struct repo_pkg *pkg, void *ctx)
{
    struct search_ctx *sc = ctx;
    if (contains_ci(pkg->name, sc->query) ||
        contains_ci(pkg->description, sc->query)) {
        shell_print(pkg->name);
        shell_print("  ");
        shell_println(pkg->description);
        sc->matches++;
    }
    return 0;
}

static void show_info(const char *name)
{
    struct repo_pkg pkg;
    if (!find_pkg(name, &pkg)) {
        shell_print("lpkg: package not found: ");
        shell_println(name);
        return;
    }
    shell_print("name:        "); shell_println(pkg.name);
    shell_print("version:     "); shell_println(pkg.version);
    shell_print("category:    "); shell_println(pkg.category);
    shell_print("description: "); shell_println(pkg.description);
    shell_print("depends:     "); shell_println(pkg.depends);
    shell_print("status:      ");
    shell_println(installed_contains(name) ? "installed" : "not installed");

    char path[160] = REPO_DIR "/";
    size_t pos = strlen(path);
    for (const char *s = name; *s && pos + 1 < sizeof(path); s++)
        path[pos++] = *s;
    const char *suffix = ".lpkg";
    while (*suffix && pos + 1 < sizeof(path))
        path[pos++] = *suffix++;
    path[pos] = '\0';
    struct ramfs_node *archive = ramfs_resolve(ramfs_root(), path);
    shell_print("archive:     ");
    shell_print(path);
    if (archive) {
        shell_print(" (");
        shell_print_dec(archive->size);
        shell_print(" bytes)");
    }
    shell_println("");
}

static void list_installed(void)
{
    static char db[4096];
    int len = read_ramfs_file(DB_FILE, db, sizeof(db));
    if (len <= 0) {
        shell_println("lpkg: no packages installed");
        return;
    }
    int pos = 0;
    while (pos < len) {
        int end = pos;
        while (end < len && db[end] != '\n')
            end++;
        char saved = db[end];
        db[end] = '\0';
        if (db[pos]) {
            shell_print("  ");
            shell_println(db + pos);
        }
        db[end] = saved;
        pos = end + 1;
    }
}

static void usage(void)
{
    shell_println("usage: lpkg <command>");
    shell_println("  list                available packages");
    shell_println("  search <query>      filter by name/description");
    shell_println("  install <name>      install (with dependencies)");
    shell_println("  remove <name>       remove installed files");
    shell_println("  info <name>         package metadata");
    shell_println("  installed           installed packages");
}

void lpkg_execute(const char *args)
{
    char tokens[3][64];
    int argc = 0;
    const char *p = args;
    while (*p && argc < 3) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        int n = 0;
        while (*p && *p != ' ' && *p != '\t' && n < 63)
            tokens[argc][n++] = *p++;
        tokens[argc][n] = '\0';
        argc++;
    }

    if (argc == 0) {
        usage();
        return;
    }
    const char *cmd = tokens[0];

    if (strcmp(cmd, "list") == 0) {
        struct list_ctx lc = {0};
        uint32_t total = (uint32_t)index_foreach(list_cb, &lc);
        shell_print("lpkg: ");
        shell_print_dec(lc.shown);
        shell_print(" shown of ");
        shell_print_dec(total);
        shell_println(" packages in repo");
    } else if (strcmp(cmd, "search") == 0) {
        if (argc < 2) { usage(); return; }
        struct search_ctx sc = {tokens[1], 0};
        index_foreach(search_cb, &sc);
        shell_print("lpkg: ");
        shell_print_dec(sc.matches);
        shell_println(" match(es)");
    } else if (strcmp(cmd, "install") == 0) {
        if (argc < 2) { usage(); return; }
        install_one(tokens[1], 0);
    } else if (strcmp(cmd, "remove") == 0) {
        if (argc < 2) { usage(); return; }
        remove_one(tokens[1]);
    } else if (strcmp(cmd, "info") == 0) {
        if (argc < 2) { usage(); return; }
        show_info(tokens[1]);
    } else if (strcmp(cmd, "installed") == 0) {
        list_installed();
    } else {
        usage();
    }
}

void lpkg_init(void)
{
    ramfs_mkdir_p(ramfs_root(), DB_DIR "/files");
}

uint32_t lpkg_installed_count(void)
{
    static char db[4096];
    int len = read_ramfs_file(DB_FILE, db, sizeof(db));
    if (len <= 0)
        return 0;
    uint32_t count = 0;
    for (int i = 0; i < len; i++)
        if (db[i] == '\n')
            count++;
    if (db[len - 1] != '\n')
        count++;
    return count;
}

uint32_t lpkg_repo_count(void)
{
    if (load_index() == 0)
        return 0;
    uint32_t count = 0;
    for (int i = 0; i < index_len; i++)
        if (index_buf[i] == '\n')
            count++;
    if (index_len > 0 && index_buf[index_len - 1] != '\n')
        count++;
    return count;
}
