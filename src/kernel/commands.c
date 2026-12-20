#include "commands.h"
#include "shell.h"
#include "cpuinfo.h"
#include "panic.h"
#include "main.h"
#include "string.h"
#include "../boot/multiboot2.h"
#include "../cpu/pit.h"
#include "../cpu/io.h"
#include "../drivers/glyph.h"
#include "../fs/ramfs.h"
#include "../mm/pmm.h"
#include "../mm/heap.h"
#include "editor.h"
#include "flaner.h"
#include "life.h"
#include "calc.h"
#include "process.h"
#include "lpkg.h"
#include "../gui/dream.h"

int linuxkpi_test(void); /* src/linuxkpi/test.c */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

static void print_help(void)
{
    shell_println("available commands:");
    shell_println("  help                show this help");
    shell_println("  clear               clear the screen");
    shell_println("  uname               print kernel name/version");
    shell_println("  cpuinfo             print CPUID vendor/brand/features");
    shell_println("  meminfo             print the Multiboot2 memory map");
    shell_println("  uptime              print seconds since boot");
    shell_println("  ls [path]           list directory contents");
    shell_println("  cd <path>           change directory");
    shell_println("  pwd                 print working directory");
    shell_println("  cat <file>          print file contents");
    shell_println("  touch <file>        create an empty file");
    shell_println("  mkdir <dir>         create a directory");
    shell_println("  rm <file>           delete a file");
    shell_println("  write <f> <text>    write text to a file");
    shell_println("  edit <file>         edit a file (Ctrl+S save, Ctrl+Q exit)");
    shell_println("  stat [path]         system/file information");
    shell_println("  heapinfo            PMM + heap usage");
    shell_println("  flaner              LunarPSD system fetch");
    shell_println("  life                Conway's Game of Life (space/r/q)");
    shell_println("  calc <expr>         integer math (dec/hex, + - * / % ())");
    shell_println("  exec <path> [args]  run a static Linux x86_64 ELF from ramfs");
    shell_println("  lpkg <cmd>          package manager (list/search/install/...)");
    shell_println("  dream               LunarDream window manager (also: gui)");
    shell_println("  linuxkpi_test       LinuxKPI shim self-test");
    shell_println("  <cmd>               run an installed package from /bin");
    shell_println("  peek <hex_addr>     read 64 bits at an address");
    shell_println("  glyph <0-6>         light N of the 6 Glyph segments");
    shell_println("  panic               trigger the panic screen");
    shell_println("  reboot              reset the machine");
}

static void print_cpuinfo(void)
{
    struct cpu_info info;
    cpu_info_get(&info);

    shell_print("vendor: ");
    shell_println(info.vendor);
    shell_print("brand: ");
    shell_println(info.brand[0] ? info.brand : "(unknown)");
    shell_print("max leaf: ");
    shell_print_hex(info.max_leaf);
    shell_println("");

    uint32_t edx = info.leaf1_edx;
    uint32_t ecx = info.leaf1_ecx;
    shell_print("features:");
#define FEAT_D(bitword, bit, token) \
    do { if (bitword & (1u << (bit))) shell_print(" " token); } while (0)
    FEAT_D(edx, 0, "FPU");
    FEAT_D(edx, 4, "TSC");
    FEAT_D(edx, 5, "MSR");
    FEAT_D(edx, 6, "PAE");
    FEAT_D(edx, 9, "APIC");
    FEAT_D(edx, 12, "MTRR");
    FEAT_D(edx, 23, "MMX");
    FEAT_D(edx, 24, "FXSR");
    FEAT_D(edx, 25, "SSE");
    FEAT_D(edx, 26, "SSE2");
    shell_println("");
    FEAT_D(ecx, 0, "SSE3");
    FEAT_D(ecx, 9, "SSSE3");
    FEAT_D(ecx, 19, "SSE4.1");
    FEAT_D(ecx, 20, "SSE4.2");
    FEAT_D(ecx, 23, "POPCNT");
    FEAT_D(ecx, 25, "AES");
    FEAT_D(ecx, 28, "AVX");
    FEAT_D(ecx, 30, "RDRAND");
    FEAT_D(ecx, 31, "HYPERVISOR");
    shell_println("");
    shell_print("extended:");
    FEAT_D(info.ext_edx, 20, "NX");
    FEAT_D(info.ext_edx, 29, "LM");
    shell_println("");
#undef FEAT_D
}

static const char *mmap_type_name(uint32_t type)
{
    switch (type) {
    case 1: return "usable";
    case 2: return "reserved";
    case 3: return "ACPI reclaimable";
    case 4: return "ACPI NVS";
    case 5: return "bad RAM";
    default: return "unknown";
    }
}

static void print_meminfo(void)
{
    const struct mb2_info_header *info =
        (const struct mb2_info_header *)(uintptr_t)vezer_mb2_info;
    uint8_t *p = (uint8_t *)info + sizeof(*info);
    uint8_t *end = (uint8_t *)info + info->total_size;

    while (p + sizeof(struct mb2_tag) <= end) {
        const struct mb2_tag *tag = (const struct mb2_tag *)p;
        if (tag->type == MB2_TAG_MEMORY_MAP) {
            const struct mb2_tag_mmap *mmap = (const struct mb2_tag_mmap *)p;
            if (mmap->entry_size < sizeof(struct mb2_mmap_entry)) {
                shell_println("meminfo: bad memory-map entry size");
                return;
            }
            uint32_t count = (mmap->size - sizeof(*mmap)) / mmap->entry_size;
            const uint8_t *entry_ptr = p + sizeof(*mmap);
            uint64_t usable = 0;
            uint64_t total = 0;

            shell_print("memory map: ");
            shell_print_dec(count);
            shell_println(" regions");
            for (uint32_t i = 0; i < count; i++) {
                const struct mb2_mmap_entry *e =
                    (const struct mb2_mmap_entry *)(entry_ptr +
                                                     (size_t)i * mmap->entry_size);
                total += e->len;
                if (e->type == 1)
                    usable += e->len;
                shell_print("  ");
                shell_print_hex(e->addr);
                shell_print(" len=");
                shell_print_dec(e->len);
                shell_print(" ");
                shell_println(mmap_type_name(e->type));
            }
            shell_print("usable: ");
            shell_print_dec(usable);
            shell_print(" bytes (");
            shell_print_dec(usable >> 20);
            shell_println(" MiB)");
            shell_print("other: ");
            shell_print_dec(total - usable);
            shell_println(" bytes");
            return;
        }
        if (tag->type == MB2_TAG_END || tag->size == 0)
            break;
        p += (tag->size + 7u) & ~7u;
    }
    shell_println("meminfo: no memory map tag found");
}

static void print_uptime(void)
{
    uint64_t ticks = pit_ticks();
    shell_print("uptime: ");
    shell_print_dec(ticks / 100);
    shell_print(" s (");
    shell_print_dec(ticks);
    shell_print(" ticks at 100 Hz)");
    shell_println("");
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_hex_u64(const char *s, uint64_t *out)
{
    while (*s == ' ' || *s == '\t')
        s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    if (hex_digit(*s) < 0)
        return false;
    uint64_t value = 0;
    while (hex_digit(*s) >= 0) {
        value = (value << 4) | (uint64_t)hex_digit(*s);
        s++;
    }
    *out = value;
    return true;
}

static bool parse_dec_u64(const char *s, uint64_t *out)
{
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s < '0' || *s > '9')
        return false;
    uint64_t value = 0;
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (uint64_t)(*s - '0');
        s++;
    }
    *out = value;
    return true;
}

static void do_peek(const char *arg)
{
    uint64_t addr;
    if (!parse_hex_u64(arg, &addr)) {
        shell_println("usage: peek <hex_addr>");
        return;
    }
    /* Identity-mapped read. An unmapped address deliberately
     * lands on the M2 panic screen (#PF) — that is the contract. */
    uint64_t value = *(volatile uint64_t *)(uintptr_t)addr;
    shell_print_hex(addr);
    shell_print(" = ");
    shell_print_hex(value);
    shell_println("");
}

static void do_glyph(const char *arg)
{
    uint64_t n;
    if (!parse_dec_u64(arg, &n) || n > 6) {
        shell_println("usage: glyph <0-6>");
        return;
    }
    glyph_set_count((uint32_t)n);
    shell_print("glyph: ");
    shell_print_dec(n);
    shell_println(" segment(s) lit");
}

static void reboot_delay(void)
{
    for (volatile uint32_t i = 0; i < 1000000u; i++)
        ;
}

static void do_reboot(void)
{
    shell_println("rebooting...");
    reboot_delay();

    /* Chipset reset-control register (i440FX/Q35 in QEMU). */
    outb(0xCF9, 0x06); /* soft reset */
    reboot_delay();
    outb(0xCF9, 0x0E); /* full reset */
    reboot_delay();

    /* Keyboard-controller reset pulse (wait for input buffer empty). */
    while (inb(0x64) & 0x02)
        ;
    outb(0x64, 0xFE);
    reboot_delay();
    for (;;)
        __asm__ volatile ("cli; hlt");
}

static void fs_error(const char *op, const char *arg, int rc)
{
    const char *msg = "Error";
    switch (rc) {
    case RAMFS_ENOENT: msg = "No such file or directory"; break;
    case RAMFS_ENOTDIR: msg = "Not a directory"; break;
    case RAMFS_EISDIR: msg = "Is a directory"; break;
    case RAMFS_EEXIST: msg = "File exists"; break;
    case RAMFS_ENOTEMPTY: msg = "Directory not empty"; break;
    case RAMFS_ENOMEM: msg = "Out of memory"; break;
    case RAMFS_EINVAL: msg = "Invalid argument"; break;
    default: break;
    }
    shell_print(op);
    shell_print(": ");
    shell_print(arg);
    shell_print(": ");
    shell_println(msg);
}

static void ls_print_cb(struct ramfs_node *node, void *ctx)
{
    (void)ctx;
    shell_print(node->name);
    if (ramfs_is_dir(node))
        shell_print("/");
    shell_println("");
}

static void do_ls(const char *arg)
{
    struct ramfs_node *node = arg[0] ? ramfs_resolve(shell_cwd(), arg)
                                     : shell_cwd();
    if (!node) {
        fs_error("ls", arg, RAMFS_ENOENT);
        return;
    }
    if (ramfs_is_file(node)) {
        shell_println(arg[0] ? arg : node->name);
        return;
    }
    ramfs_list(node, ls_print_cb, NULL);
}

static void do_cd(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: cd <path>");
        return;
    }
    struct ramfs_node *node = ramfs_resolve(shell_cwd(), arg);
    if (!node) {
        fs_error("cd", arg, RAMFS_ENOENT);
        return;
    }
    if (!ramfs_is_dir(node)) {
        fs_error("cd", arg, RAMFS_ENOTDIR);
        return;
    }
    shell_set_cwd(node);
}

static void do_cat(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: cat <file>");
        return;
    }
    struct ramfs_node *node = ramfs_resolve(shell_cwd(), arg);
    if (!node) {
        fs_error("cat", arg, RAMFS_ENOENT);
        return;
    }
    if (ramfs_is_dir(node)) {
        fs_error("cat", arg, RAMFS_EISDIR);
        return;
    }
    shell_print_bytes(node->data, (size_t)node->size);
    if (node->size == 0 || node->data[node->size - 1] != '\n')
        shell_println("");
}

static void do_touch(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: touch <file>");
        return;
    }
    struct ramfs_node *node;
    int rc = ramfs_create_file(shell_cwd(), arg, &node);
    if (rc != RAMFS_OK)
        fs_error("touch", arg, rc);
}

static void do_mkdir_cmd(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: mkdir <dir>");
        return;
    }
    int rc = ramfs_mkdir(shell_cwd(), arg);
    if (rc != RAMFS_OK)
        fs_error("mkdir", arg, rc);
}

static void do_rm(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: rm <file>");
        return;
    }
    struct ramfs_node *node = ramfs_resolve(shell_cwd(), arg);
    if (!node) {
        fs_error("rm", arg, RAMFS_ENOENT);
        return;
    }
    if (ramfs_is_dir(node)) {
        fs_error("rm", arg, RAMFS_EISDIR);
        return;
    }
    int rc = ramfs_delete(shell_cwd(), arg);
    if (rc != RAMFS_OK)
        fs_error("rm", arg, rc);
}

static void do_write_cmd(const char *arg)
{
    char file[128];
    uint32_t n = 0;
    while (arg[n] && arg[n] != ' ' && arg[n] != '\t') {
        if (n >= sizeof(file) - 1) {
            shell_println("usage: write <file> <text>");
            return;
        }
        file[n] = arg[n];
        n++;
    }
    file[n] = '\0';
    const char *text = arg + n;
    while (*text == ' ' || *text == '\t')
        text++;
    if (file[0] == '\0' || *text == '\0') {
        shell_println("usage: write <file> <text>");
        return;
    }
    int rc = ramfs_write(shell_cwd(), file, text, strlen(text));
    if (rc != RAMFS_OK)
        fs_error("write", file, rc);
}

static void print_pmm_heap_stats(void)
{
    uint64_t usable = pmm_usable_frame_count();
    uint64_t free_frames = pmm_free_frame_count();
    uint64_t heap_total = heap_total_memory();
    uint64_t heap_free = heap_free_memory();

    shell_println("PMM:");
    shell_print("  usable frames: ");
    shell_print_dec(usable);
    shell_print(" (");
    shell_print_dec((usable * 4096u) >> 20);
    shell_println(" MiB)");
    shell_print("  free frames: ");
    shell_print_dec(free_frames);
    shell_print(" (");
    shell_print_dec((free_frames * 4096u) >> 20);
    shell_println(" MiB)");
    shell_print("  reserved/used frames: ");
    shell_print_dec(usable - free_frames);
    shell_println("");
    shell_println("heap:");
    shell_print("  total: ");
    shell_print_dec(heap_total);
    shell_print(" bytes");
    shell_println("");
    shell_print("  free: ");
    shell_print_dec(heap_free);
    shell_println(" bytes");
    shell_print("  used (incl. block headers): ");
    shell_print_dec(heap_total - heap_free);
    shell_println(" bytes");
}

static void do_stat(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("Vezer stats:");
        print_pmm_heap_stats();
        shell_print("  uptime: ");
        shell_print_dec(pit_ticks() / 100);
        shell_println(" s");
        shell_print("  cwd: ");
        shell_println(shell_cwd_path());
        return;
    }

    struct ramfs_node *node = ramfs_resolve(shell_cwd(), arg);
    if (!node) {
        fs_error("stat", arg, RAMFS_ENOENT);
        return;
    }
    char canonical[128];
    shell_print("path: ");
    if (ramfs_canonical(node, canonical, sizeof(canonical)) == RAMFS_OK)
        shell_println(canonical);
    else
        shell_println(arg);

    if (ramfs_is_dir(node)) {
        uint64_t children = 0;
        for (struct ramfs_node *c = node->first_child; c; c = c->next_sibling)
            children++;
        shell_println("type: directory");
        shell_print("children: ");
        shell_print_dec(children);
        shell_println("");
    } else {
        shell_println("type: file");
        shell_print("size: ");
        shell_print_dec(node->size);
        shell_println(" bytes");
    }
}

static void exec_path_with_args(const char *path, const char *rest)
{
    static char args_storage[8][64];
    char *argv[8];
    int argc = 0;
    const char *p = rest;

    while (*p && argc < 8) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0')
            break;
        uint32_t m = 0;
        while (*p && *p != ' ' && *p != '\t' && m < sizeof(args_storage[0]) - 1)
            args_storage[argc][m++] = *p++;
        args_storage[argc][m] = '\0';
        argv[argc] = args_storage[argc];
        argc++;
    }

    struct ramfs_node *node = ramfs_resolve(shell_cwd(), path);
    if (!node) {
        fs_error("exec", path, RAMFS_ENOENT);
        return;
    }
    if (ramfs_is_dir(node)) {
        fs_error("exec", path, RAMFS_EISDIR);
        return;
    }

    int code;
    /* Shebang: "#!/lib/lunarbox.elf <applet>" packages are tiny
     * stubs over the shared multicall ELF. */
    if (node->size >= 2 && node->data[0] == '#' && node->data[1] == '!') {
        char interp[96];
        char iarg[48];
        uint64_t i = 2;
        uint32_t n = 0;
        while (i < node->size && (node->data[i] == ' ' || node->data[i] == '\t'))
            i++;
        while (i < node->size && node->data[i] != ' ' && node->data[i] != '\t' &&
               node->data[i] != '\n' && n < sizeof(interp) - 1)
            interp[n++] = (char)node->data[i++];
        interp[n] = '\0';
        while (i < node->size && (node->data[i] == ' ' || node->data[i] == '\t'))
            i++;
        n = 0;
        while (i < node->size && node->data[i] != '\n' && n < sizeof(iarg) - 1)
            iarg[n++] = (char)node->data[i++];
        while (n > 0 && (iarg[n - 1] == ' ' || iarg[n - 1] == '\t'))
            n--;
        iarg[n] = '\0';

        if (interp[0] == '\0') {
            shell_println("exec: empty shebang interpreter");
            return;
        }
        struct ramfs_node *target = ramfs_resolve(shell_cwd(), interp);
        if (!target || ramfs_is_dir(target)) {
            fs_error("exec", interp, RAMFS_ENOENT);
            return;
        }
        if (target->size >= 2 && target->data[0] == '#' && target->data[1] == '!') {
            shell_println("exec: nested shebang not supported");
            return;
        }

        static char sb_storage[10][64];
        char *sb_argv[10];
        int sb_argc = 0;
        sb_argv[sb_argc++] = interp;
        if (iarg[0]) {
            uint32_t m = 0;
            while (iarg[m] && m < sizeof(sb_storage[0]) - 1) {
                sb_storage[0][m] = iarg[m];
                m++;
            }
            sb_storage[0][m] = '\0';
            sb_argv[sb_argc++] = sb_storage[0];
        }
        /* Stub convention: the applet id is followed by the real
         * arguments (the script path itself is not passed, since
         * the interpreter is the shared multicall ELF). */
        for (int a = 0; a < argc && sb_argc < 10; a++)
            sb_argv[sb_argc++] = argv[a];

        code = user_exec(target, interp, &sb_argv[1], sb_argc - 1);
    } else {
        code = user_exec(node, path, argv, argc);
    }
    shell_print("process exited with code ");
    shell_print_dec((uint64_t)code);
    shell_println("");
}

static void do_exec(const char *arg)
{
    char path[128];
    const char *p = arg;

    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0') {
        shell_println("usage: exec <path> [args...]");
        return;
    }
    uint32_t n = 0;
    while (*p && *p != ' ' && *p != '\t') {
        if (n >= sizeof(path) - 1) {
            shell_println("exec: path too long");
            return;
        }
        path[n++] = *p++;
    }
    path[n] = '\0';
    exec_path_with_args(path, p);
}

static void do_calc(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: calc <expr>   e.g. calc 0x1000 + 512");
        return;
    }
    int64_t result;
    const char *error;
    if (calc_eval(arg, &result, &error) != 0) {
        shell_print("calc: ");
        shell_println(error);
        return;
    }
    shell_print("= ");
    if (result < 0) {
        shell_print("-");
        shell_print_dec((uint64_t)(-(result + 1)) + 1u);
    } else {
        shell_print_dec((uint64_t)result);
    }
    shell_print(" (");
    shell_print_hex((uint64_t)result);
    shell_println(")");
}

static void do_edit_cmd(const char *arg)
{
    if (arg[0] == '\0') {
        shell_println("usage: edit <file>");
        return;
    }
    struct ramfs_node *node = ramfs_resolve(shell_cwd(), arg);
    if (node && ramfs_is_dir(node)) {
        fs_error("edit", arg, RAMFS_EISDIR);
        return;
    }
    editor_edit(shell_cwd(), arg, node);
}

void commands_execute(const char *line)
{
    const char *p = line;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0')
        return;

    char cmd[32];
    uint32_t n = 0;
    while (*p && *p != ' ' && *p != '\t') {
        if (n < sizeof(cmd) - 1)
            cmd[n++] = *p;
        p++;
    }
    cmd[n] = '\0';
    while (*p == ' ' || *p == '\t')
        p++;
    const char *arg = p;

    if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "clear") == 0) {
        shell_clear();
    } else if (strcmp(cmd, "uname") == 0) {
        shell_println("Vezer 0.7.0-vezer x86_64");
    } else if (strcmp(cmd, "cpuinfo") == 0) {
        print_cpuinfo();
    } else if (strcmp(cmd, "meminfo") == 0) {
        print_meminfo();
    } else if (strcmp(cmd, "uptime") == 0) {
        print_uptime();
    } else if (strcmp(cmd, "peek") == 0) {
        do_peek(arg);
    } else if (strcmp(cmd, "glyph") == 0) {
        do_glyph(arg);
    } else if (strcmp(cmd, "ls") == 0) {
        do_ls(arg);
    } else if (strcmp(cmd, "cd") == 0) {
        do_cd(arg);
    } else if (strcmp(cmd, "pwd") == 0) {
        shell_println(shell_cwd_path());
    } else if (strcmp(cmd, "cat") == 0) {
        do_cat(arg);
    } else if (strcmp(cmd, "touch") == 0) {
        do_touch(arg);
    } else if (strcmp(cmd, "mkdir") == 0) {
        do_mkdir_cmd(arg);
    } else if (strcmp(cmd, "rm") == 0) {
        do_rm(arg);
    } else if (strcmp(cmd, "write") == 0) {
        do_write_cmd(arg);
    } else if (strcmp(cmd, "edit") == 0) {
        do_edit_cmd(arg);
    } else if (strcmp(cmd, "stat") == 0) {
        do_stat(arg);
    } else if (strcmp(cmd, "heapinfo") == 0) {
        print_pmm_heap_stats();
    } else if (strcmp(cmd, "flaner") == 0) {
        flaner_print();
    } else if (strcmp(cmd, "exec") == 0) {
        do_exec(arg);
    } else if (strcmp(cmd, "lpkg") == 0) {
        lpkg_execute(arg);
    } else if (strcmp(cmd, "dream") == 0 || strcmp(cmd, "gui") == 0) {
        dream_run();
    } else if (strcmp(cmd, "linuxkpi_test") == 0) {
        linuxkpi_test();
    } else if (strcmp(cmd, "life") == 0) {
        life_run();
    } else if (strcmp(cmd, "calc") == 0) {
        do_calc(arg);
    } else if (strcmp(cmd, "panic") == 0) {
        shell_println("panicking (panic command)...");
        panic("explicit panic via 'panic' command");
    } else if (strcmp(cmd, "reboot") == 0) {
        do_reboot();
    } else {
        /* Direct execution: a path to an executable file runs it. */
        struct ramfs_node *node = ramfs_resolve(shell_cwd(), cmd);
        if (node && ramfs_is_file(node)) {
            do_exec(line);
            return;
        }
        /* Installed package: /bin/<cmd> runs by bare name. */
        char binpath[96];
        uint32_t pos = 0;
        const char *prefix = "/bin/";
        while (*prefix && pos + 1 < sizeof(binpath))
            binpath[pos++] = *prefix++;
        for (const char *s = cmd; *s && pos + 1 < sizeof(binpath); s++)
            binpath[pos++] = *s;
        binpath[pos] = '\0';
        node = ramfs_resolve(shell_cwd(), binpath);
        if (node && ramfs_is_file(node)) {
            exec_path_with_args(binpath, arg);
            return;
        }
        shell_print("unknown command: ");
        shell_println(cmd);
        shell_println("type 'help' for available commands");
    }
}
