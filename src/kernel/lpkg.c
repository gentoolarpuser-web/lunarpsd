#include "lpkg.h"
#include "shell.h"
#include "string.h"
#include "../fs/ramfs.h"

#define REPO_DB_PATH "/var/repo/REPO.DB"
#define DB_DIR "/var/db/lpkg"
#define DB_FILE "/var/db/lpkg/installed.db"
#define MANIFEST_DIR "/var/db/lpkg/files"
#define SHARED_ELF "/lib/lunarbox.elf"
#define RECORD_SIZE 64u
#define MAX_DEPTH 8
#define NO_DEP 0xFFFFFFFFu
#define LIST_PAGE 25u
#define VERSION "0.7.0"

/* Fixed 64-byte REPO.DB record; the DB is sorted by name. */
struct repo_record {
    char name[30];
    char category[8];
    char applet[14];
    uint32_t dep_index;
    uint8_t flags;
    uint8_t reserved[7];
} __attribute__((packed));

/* The 8 essential packages pre-installed at boot. */
static const char *const base_packages[] = {
    "ls", "cat", "echo", "pwd", "mkdir", "rm", "cp", "mv",
};

static struct ramfs_node *repo_node;
static uint64_t repo_count;

/* --- ramfs helpers -------------------------------------------------- */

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

/* --- repository (queried in place, no copy) -------------------------- */

static int load_repo(void)
{
    if (repo_node)
        return 1;
    struct ramfs_node *node = ramfs_resolve(ramfs_root(), REPO_DB_PATH);
    if (!node || !ramfs_is_file(node) || node->size < RECORD_SIZE)
        return 0;
    repo_node = node;
    repo_count = node->size / RECORD_SIZE;
    return 1;
}

static const struct repo_record *record_at(uint64_t index)
{
    return (const struct repo_record *)(repo_node->data + index * RECORD_SIZE);
}

/* Bounded compare of a record's fixed-size name field with a C string. */
static int record_name_cmp(const struct repo_record *r, const char *name)
{
    for (uint32_t i = 0; i < sizeof(r->name); i++) {
        unsigned char a = (unsigned char)r->name[i];
        unsigned char b = (unsigned char)name[i];
        if (a != b)
            return a < b ? -1 : 1;
        if (a == '\0')
            return 0;
    }
    return name[sizeof(r->name)] ? -1 : 0;
}

static void record_name(const struct repo_record *r, char *out, size_t size)
{
    size_t i = 0;
    while (i < sizeof(r->name) && r->name[i] && i + 1 < size) {
        out[i] = r->name[i];
        i++;
    }
    out[i] = '\0';
}

static void record_field(const char *src, size_t src_len, char *out, size_t size)
{
    size_t i = 0;
    while (i < src_len && src[i] && i + 1 < size) {
        out[i] = src[i];
        i++;
    }
    out[i] = '\0';
}

/* O(log N) binary search over the sorted records. */
static int repo_find(const char *name, uint32_t *index_out)
{
    if (!load_repo())
        return 0;
    uint64_t lo = 0, hi = repo_count;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        int cmp = record_name_cmp(record_at(mid), name);
        if (cmp == 0) {
            *index_out = (uint32_t)mid;
            return 1;
        }
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

/* --- installed database (small text file) ---------------------------- */

static int installed_contains(const char *name)
{
    static char db[2048];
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

static int db_update(const char *name, const char *version,
                     const char *category, int remove)
{
    static char db[2048];
    static char out[2048];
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
            int w = out_len;
            memcpy(out + w, name, name_len); w += (int)name_len;
            out[w++] = '|';
            memcpy(out + w, version, vlen); w += (int)vlen;
            out[w++] = '|';
            memcpy(out + w, category, clen); w += (int)clen;
            out[w++] = '\n';
            out_len = w;
        }
    }
    return write_ramfs_file(DB_FILE, out, (uint64_t)out_len) == RAMFS_OK ? 0 : -1;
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

/* --- install / remove ------------------------------------------------ */

static int write_stub(const char *name, const char *applet)
{
    char stub[64];
    size_t pos = 0;
    const char *prefix = "#!" SHARED_ELF " ";
    while (*prefix && pos + 1 < sizeof(stub))
        stub[pos++] = *prefix++;
    for (const char *s = applet; *s && pos + 1 < sizeof(stub); s++)
        stub[pos++] = *s;
    stub[pos++] = '\n';

    char binpath[96];
    size_t b = 0;
    const char *bin = "/bin/";
    while (*bin && b + 1 < sizeof(binpath))
        binpath[b++] = *bin++;
    for (const char *s = name; *s && b + 1 < sizeof(binpath); s++)
        binpath[b++] = *s;
    binpath[b] = '\0';
    return write_ramfs_file(binpath, stub, pos);
}

static int install_one(const char *name, int depth)
{
    if (depth > MAX_DEPTH) {
        shell_println("lpkg: dependency too deep (cycle?)");
        return -1;
    }
    uint32_t index;
    if (!repo_find(name, &index)) {
        shell_print("lpkg: package not found: ");
        shell_println(name);
        return -1;
    }
    const struct repo_record *r = record_at(index);
    if (installed_contains(name)) {
        shell_print("lpkg: ");
        shell_print(name);
        shell_println(" is already installed");
        return 0;
    }

    if (r->dep_index != NO_DEP && r->dep_index < repo_count) {
        char dep[40];
        record_name(record_at(r->dep_index), dep, sizeof(dep));
        shell_print("lpkg: resolving dependency ");
        shell_println(dep);
        if (install_one(dep, depth + 1) < 0)
            return -1;
    }

    char applet[16];
    char category[12];
    record_field(r->applet, sizeof(r->applet), applet, sizeof(applet));
    record_field(r->category, sizeof(r->category), category, sizeof(category));

    if (write_stub(name, applet[0] ? applet : name) != RAMFS_OK) {
        shell_println("lpkg: out of memory writing stub");
        return -1;
    }

    char manifest[96];
    char binpath[96] = "/bin/";
    size_t b = strlen(binpath);
    for (const char *s = name; *s && b + 1 < sizeof(binpath); s++)
        binpath[b++] = *s;
    binpath[b] = '\0';
    manifest_path(name, manifest, sizeof(manifest));
    write_ramfs_file(manifest, binpath, strlen(binpath));
    char nl = '\n';
    ramfs_write_at(ramfs_resolve(ramfs_root(), manifest), strlen(binpath), &nl, 1);

    db_update(name, VERSION, category, 0);

    shell_print("lpkg: installed ");
    shell_print(name);
    shell_print(" (");
    shell_print(applet);
    shell_println(")");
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
    static char list[512];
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
    db_update(name, "", "", 1);

    shell_print("lpkg: removed ");
    shell_print(name);
    shell_print(" (");
    shell_print_dec((uint64_t)removed);
    shell_println(" files)");
    return 0;
}

/* --- shell subcommands ------------------------------------------------ */

static int contains_ci(const char *haystack, const char *needle)
{
    char n[40];
    size_t i = 0;
    for (; needle[i] && i + 1 < sizeof(n); i++) {
        char c = needle[i];
        n[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    n[i] = '\0';
    size_t nlen = i;
    if (nlen == 0)
        return 1;

    for (size_t start = 0; haystack[start]; start++) {
        size_t k = 0;
        while (k < nlen && haystack[start + k]) {
            char c = haystack[start + k];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c + 32);
            if (c != n[k])
                break;
            k++;
        }
        if (k == nlen)
            return 1;
    }
    return 0;
}

static void print_record(uint64_t index, int verbose)
{
    const struct repo_record *r = record_at(index);
    char name[40], category[12], applet[16];
    record_name(r, name, sizeof(name));
    record_field(r->category, sizeof(r->category), category, sizeof(category));
    record_field(r->applet, sizeof(r->applet), applet, sizeof(applet));

    if (verbose) {
        shell_print("name:        "); shell_println(name);
        shell_print("version:     "); shell_println(VERSION);
        shell_print("category:    "); shell_println(category);
        shell_print("applet:      "); shell_println(applet);
        shell_print("depends:     ");
        if (r->dep_index == NO_DEP) {
            shell_println("-");
        } else {
            char dep[40];
            record_name(record_at(r->dep_index), dep, sizeof(dep));
            shell_println(dep);
        }
        shell_print("description: ");
        shell_print(category);
        shell_print(" package for the LunarPSD lunarbox toolset (");
        shell_print(applet);
        shell_println(")");
        shell_print("record:      ");
        shell_print_dec(index);
        shell_println(" in REPO.DB");
        shell_print("status:      ");
        shell_println(installed_contains(name) ? "[installed]" : "[available]");
        return;
    }

    shell_print(name);
    shell_print("  ");
    shell_print(category);
    if (installed_contains(name))
        shell_print("  [installed]");
    shell_println("");
}

static void cmd_stats(void)
{
    if (!load_repo()) {
        shell_println("lpkg: REPO.DB unavailable");
        return;
    }
    /* One linear pass for the category histogram (8 categories). */
    char cats[8][12];
    uint32_t counts[8] = {0};
    uint32_t ncats = 0;
    for (uint64_t i = 0; i < repo_count; i++) {
        char c[12];
        record_field(record_at(i)->category, sizeof(record_at(i)->category),
                     c, sizeof(c));
        uint32_t k = 0;
        while (k < ncats && strcmp(cats[k], c) != 0)
            k++;
        if (k == ncats && ncats < 8) {
            memcpy(cats[ncats], c, sizeof(c));
            ncats++;
        }
        if (k < 8)
            counts[k]++;
    }
    shell_print("total packages:  "); shell_print_dec(repo_count); shell_println("");
    shell_print("categories:      "); shell_print_dec(ncats); shell_println("");
    for (uint32_t k = 0; k < ncats; k++) {
        shell_print("  ");
        shell_print(cats[k]);
        shell_print(": ");
        shell_print_dec(counts[k]);
        shell_println("");
    }
    shell_print("REPO.DB size:    "); shell_print_dec(repo_node->size);
    shell_println(" bytes");
    shell_print("record size:     "); shell_print_dec(RECORD_SIZE);
    shell_println(" bytes (sorted, binary search O(log N))");
    shell_print("installed:       "); shell_print_dec(lpkg_installed_count());
    shell_println("");
    shell_print("available:       "); shell_print_dec(repo_count - lpkg_installed_count());
    shell_println("");
}

static void cmd_list(const char *page_arg)
{
    if (!load_repo()) {
        shell_println("lpkg: REPO.DB unavailable");
        return;
    }
    uint64_t page = 1;
    if (page_arg[0]) {
        uint64_t v = 0;
        const char *p = page_arg;
        while (*p >= '0' && *p <= '9')
            v = v * 10 + (uint64_t)(*p++ - '0');
        if (v > 0)
            page = v;
    }
    uint64_t pages = (repo_count + LIST_PAGE - 1) / LIST_PAGE;
    if (page > pages)
        page = pages;
    uint64_t start = (page - 1) * LIST_PAGE;
    uint64_t end = start + LIST_PAGE;
    if (end > repo_count)
        end = repo_count;
    for (uint64_t i = start; i < end; i++)
        print_record(i, 0);
    shell_print("lpkg: page ");
    shell_print_dec(page);
    shell_print("/");
    shell_print_dec(pages);
    shell_print(" (");
    shell_print_dec(repo_count);
    shell_println(" packages)");
}

static void cmd_search(const char *query)
{
    if (!load_repo()) {
        shell_println("lpkg: REPO.DB unavailable");
        return;
    }
    if (query[0] == '\0') {
        shell_println("usage: lpkg search <query>");
        return;
    }
    uint64_t matches = 0;
    uint64_t printed = 0;
    for (uint64_t i = 0; i < repo_count; i++) {
        char name[40];
        record_name(record_at(i), name, sizeof(name));
        if (contains_ci(name, query)) {
            matches++;
            if (printed < LIST_PAGE) {
                print_record(i, 0);
                printed++;
            }
        }
    }
    shell_print("lpkg: ");
    shell_print_dec(matches);
    shell_println(" match(es)");
}

static void cmd_info(const char *name)
{
    uint32_t index;
    if (name[0] == '\0') {
        shell_println("usage: lpkg info <name>");
        return;
    }
    if (!repo_find(name, &index)) {
        shell_print("lpkg: package not found: ");
        shell_println(name);
        return;
    }
    print_record(index, 1);
}

static void cmd_installed(void)
{
    static char db[2048];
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
    shell_println("  stats               repository statistics");
    shell_println("  list [page]         25 packages per page");
    shell_println("  search <query>      match names (up to 25 shown)");
    shell_println("  info <name>         metadata via binary search");
    shell_println("  install <name>      install with dependencies");
    shell_println("  remove <name>       remove installed files");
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
    if (strcmp(cmd, "stats") == 0)
        cmd_stats();
    else if (strcmp(cmd, "list") == 0)
        cmd_list(argc > 1 ? tokens[1] : "");
    else if (strcmp(cmd, "search") == 0)
        cmd_search(argc > 1 ? tokens[1] : "");
    else if (strcmp(cmd, "info") == 0)
        cmd_info(argc > 1 ? tokens[1] : "");
    else if (strcmp(cmd, "install") == 0) {
        if (argc < 2) usage();
        else install_one(tokens[1], 0);
    } else if (strcmp(cmd, "remove") == 0) {
        if (argc < 2) usage();
        else remove_one(tokens[1]);
    } else if (strcmp(cmd, "installed") == 0)
        cmd_installed();
    else
        usage();
}

void lpkg_init(void)
{
    ramfs_mkdir_p(ramfs_root(), DB_DIR "/files");
    if (!load_repo()) {
        shell_println("lpkg: REPO.DB missing from initrd");
        return;
    }
    /* Pre-install the essential base packages. */
    for (size_t i = 0; i < sizeof(base_packages) / sizeof(base_packages[0]); i++) {
        const char *name = base_packages[i];
        uint32_t index;
        if (!repo_find(name, &index) || installed_contains(name))
            continue;
        char applet[16], category[12];
        record_field(record_at(index)->applet, sizeof(record_at(index)->applet),
                     applet, sizeof(applet));
        record_field(record_at(index)->category, sizeof(record_at(index)->category),
                     category, sizeof(category));
        if (write_stub(name, applet[0] ? applet : name) != RAMFS_OK)
            continue;
        char manifest[96];
        manifest_path(name, manifest, sizeof(manifest));
        char binpath[96] = "/bin/";
        size_t b = strlen(binpath);
        for (const char *s = name; *s && b + 1 < sizeof(binpath); s++)
            binpath[b++] = *s;
        binpath[b] = '\0';
        write_ramfs_file(manifest, binpath, strlen(binpath));
        char nl = '\n';
        ramfs_write_at(ramfs_resolve(ramfs_root(), manifest),
                       strlen(binpath), &nl, 1);
        db_update(name, VERSION, category, 0);
    }
}

uint32_t lpkg_installed_count(void)
{
    static char db[2048];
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
    return load_repo() ? (uint32_t)repo_count : 0;
}
