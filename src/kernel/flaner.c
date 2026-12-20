#include "flaner.h"
#include "shell.h"
#include "string.h"
#include "cpuinfo.h"
#include "../drivers/framebuffer.h"
#include "../drivers/serial.h"
#include "../cpu/pit.h"
#include "../mm/pmm.h"
#include "../mm/heap.h"
#include "../fs/ramfs.h"
#include "lpkg.h"
#include <stddef.h>

#define ART_ROWS 20u
#define ART_COLS 36u
#define LINE_H 16u
#define CHAR_W 8u
#define START_X 16u
#define ART_TELE_GAP 32u /* 4 character cells between art and telemetry */
#define TELE_X (START_X + ART_COLS * CHAR_W + ART_TELE_GAP)
#define SCROLL_TOP 56u
#define PALETTE_GAP 20u
#define PALETTE_H 20u
#define TOTAL_H (ART_ROWS * 16u + PALETTE_GAP + PALETTE_H + 4u + 16u + 16u)

/* Moon art: shading @ # % + : . ; stars * + . o .
 * moon_class marks each cell as moon ('M') or star ('S') so that
 * shared characters (+ and .) get the right palette in each role. */
static const char *const moon_art[ART_ROWS] = {
    " .               *",
    "        +                 .",
    "*                                +",
    "    .       ###@%%%:::        o",
    "         ##@##%%::::::::.          +",
    "       @#+##%#%::::.:::::::",
    " .    ##o#%#@%.::::::::::.::     .",
    "     ###@#+#%:::::::.::::::::",
    "    @o%#####%::.::::::::::.:::    *",
    "    %####@#%%::::::::.::::::::",
    "+   #@#####%%:::.::::::::::.::",
    "    #####o@%%:::::::::.:::::::",
    "     #@##%##%::::.::::::::::.      .",
    "      o%###@#%:::::::::.::::",
    "  o    @#####o%:::.::::::::",
    "         ###@#%%::::::::.      +",
    "            %###%%%.::       .",
    "      +               *",
    "             .                    +",
    "         .          o      *",
};

static const char *const moon_class[ART_ROWS] = {
    " S               S",
    "        S                 S",
    "S                                S",
    "    S       MMMMMMMMM        S",
    "         MMMMMMMMMMMMMMM          S",
    "       MMMMMMMMMMMMMMMMMMM",
    " S    MMMMMMMMMMMMMMMMMMMM     S",
    "     MMMMMMMMMMMMMMMMMMMMMM",
    "    MMMMMMMMMMMMMMMMMMMMMMMM    S",
    "    MMMMMMMMMMMMMMMMMMMMMMMM",
    "S   MMMMMMMMMMMMMMMMMMMMMMMM",
    "    MMMMMMMMMMMMMMMMMMMMMMMM",
    "     MMMMMMMMMMMMMMMMMMMMMM      S",
    "      MMMMMMMMMMMMMMMMMMM",
    "  S    MMMMMMMMMMMMMMMMMM",
    "         MMMMMMMMMMMMMM       S",
    "            MMMMMMMMMM       S",
    "      S               S",
    "             S                    S",
    "         S          S      S",
};

static uint32_t art_color(char c, char cls)
{
    if (cls == 'S') { /* starfield */
        switch (c) {
        case '*': return FB_AMBER;
        case 'o': return FB_AMBER;
        case '+': return FB_EARTHSHINE;
        default:  return FB_CRATER; /* '.' dust */
        }
    }
    switch (c) { /* moon shading */
    case '@': return FB_REGOLITH;
    case '#': return FB_REGOLITH;
    case '%': return FB_REGOLITH;
    case '+': return FB_CRATER;
    case ':': return FB_CRATER;
    case '.': return FB_CRATER;
    default:  return FB_DEEP_SPACE;
    }
}

static void draw_art_line(const char *line, const char *cls, uint32_t x, uint32_t y)
{
    uint32_t i = 0;
    while (line[i]) {
        uint32_t color = art_color(line[i], cls ? cls[i] : 'M');
        char run[40];
        uint32_t n = 0;
        while (line[i] && art_color(line[i], cls ? cls[i] : 'M') == color &&
               n < sizeof(run) - 1) {
            run[n++] = line[i++];
        }
        run[n] = '\0';
        x = fb_draw_string(x, y, run, color, FB_DEEP_SPACE, 1);
    }
}

static void draw_sparkle(uint32_t cx, uint32_t cy, uint32_t color)
{
    for (int d = -5; d <= 5; d++) {
        fb_putpixel((uint32_t)((int)cx + d), cy, color);
        fb_putpixel(cx, (uint32_t)((int)cy + d), color);
    }
    fb_fill_rect(cx - 1, cy - 1, 2, 2, color);
}

static uint64_t count_nodes(struct ramfs_node *node)
{
    uint64_t n = 0;
    for (struct ramfs_node *c = node->first_child; c; c = c->next_sibling)
        n += 1 + count_nodes(c);
    return n;
}

static uint32_t append_str(char *buf, size_t size, uint32_t pos, const char *s)
{
    while (*s && pos + 1 < size)
        buf[pos++] = *s++;
    buf[pos] = '\0';
    return pos;
}

static uint32_t append_dec(char *buf, size_t size, uint32_t pos, uint64_t value)
{
    char tmp[24];
    uint32_t n = 0;
    if (value == 0)
        tmp[n++] = '0';
    while (value) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos + 1 < size)
        buf[pos++] = tmp[--n];
    buf[pos] = '\0';
    return pos;
}

void flaner_print(void)
{
    const struct framebuffer_info *fb = framebuffer_get();
    uint32_t cursor_x, start_y;
    shell_get_cursor(&cursor_x, &start_y);

    /* Make room: scroll the shell region up until the whole
     * fetch block fits above the bottom edge. */
    while (start_y + TOTAL_H > fb->height - 16 && start_y > SCROLL_TOP) {
        fb_scroll_up(SCROLL_TOP, LINE_H);
        start_y -= LINE_H;
    }

    /* --- gather live telemetry --- */
    char uptime_buf[32];
    uint32_t p = 0;
    p = append_dec(uptime_buf, sizeof(uptime_buf), p, pit_ticks() / 100);
    append_str(uptime_buf, sizeof(uptime_buf), p, " s");

    char fs_buf[64];
    p = 0;
    p = append_str(fs_buf, sizeof(fs_buf), p, "ramfs (");
    p = append_dec(fs_buf, sizeof(fs_buf), p,
                   ramfs_root() ? count_nodes(ramfs_root()) : 0);
    append_str(fs_buf, sizeof(fs_buf), p, " nodes)");

    char res_buf[40];
    p = 0;
    p = append_dec(res_buf, sizeof(res_buf), p, fb->width);
    p = append_str(res_buf, sizeof(res_buf), p, "x");
    p = append_dec(res_buf, sizeof(res_buf), p, fb->height);
    p = append_str(res_buf, sizeof(res_buf), p, "x");
    append_dec(res_buf, sizeof(res_buf), p, fb->bpp);

    struct cpu_info cpu;
    cpu_info_get(&cpu);
    char cpu_buf[128];
    p = 0;
    p = append_str(cpu_buf, sizeof(cpu_buf), p, cpu.vendor);
    if (cpu.brand[0]) {
        p = append_str(cpu_buf, sizeof(cpu_buf), p, " ");
        append_str(cpu_buf, sizeof(cpu_buf), p, cpu.brand);
    }

    uint64_t usable = pmm_usable_frame_count();
    uint64_t free_frames = pmm_free_frame_count();
    char mem_buf[96];
    p = 0;
    p = append_dec(mem_buf, sizeof(mem_buf), p, ((usable - free_frames) * 4096u) >> 20);
    p = append_str(mem_buf, sizeof(mem_buf), p, " / ");
    p = append_dec(mem_buf, sizeof(mem_buf), p, (usable * 4096u) >> 20);
    p = append_str(mem_buf, sizeof(mem_buf), p, " MiB (");
    p = append_dec(mem_buf, sizeof(mem_buf), p, free_frames);
    append_str(mem_buf, sizeof(mem_buf), p, " frames)");

    uint64_t heap_total = heap_total_memory();
    uint64_t heap_used = heap_total - heap_free_memory();
    char heap_buf[64];
    p = 0;
    p = append_dec(heap_buf, sizeof(heap_buf), p, (heap_used + 1023u) / 1024u);
    p = append_str(heap_buf, sizeof(heap_buf), p, " / ");
    p = append_dec(heap_buf, sizeof(heap_buf), p, heap_total / 1024u);
    append_str(heap_buf, sizeof(heap_buf), p, " KiB");

    char pkg_buf[64];
    p = 0;
    p = append_dec(pkg_buf, sizeof(pkg_buf), p, lpkg_installed_count());
    p = append_str(pkg_buf, sizeof(pkg_buf), p, " (lpkg) / ");
    p = append_dec(pkg_buf, sizeof(pkg_buf), p, lpkg_repo_count());
    append_str(pkg_buf, sizeof(pkg_buf), p, " avail");

    /* Telemetry rows 0..13 (rows 1 and 12 are separators). */
    const char *labels[14] = {
        "", "", "OS: ", "Kernel: ", "Uptime: ", "Shell: ", "Editor: ",
        "Filesystem: ", "Resolution: ", "CPU: ", "Memory: ", "Heap: ",
        "Packages: ", "",
    };
    const char *values[14] = {
        "user@lunarpsd", "-------------",
        "LunarPSD 0.6.0 (Plain Standing Distro)",
        "Vezer 0.6.0-vezer x86_64",
        uptime_buf, "lunar-sh (built-in)", "edit (modal framebuffer)",
        fs_buf, res_buf, cpu_buf, mem_buf, heap_buf, pkg_buf,
        "-------------",
    };

    /* --- render art + telemetry side by side --- */
    for (uint32_t row = 0; row < ART_ROWS; row++) {
        uint32_t y = start_y + row * LINE_H;
        draw_art_line(moon_art[row], moon_class[row], START_X, y);

        serial_puts(moon_art[row]);
        serial_puts("  ");
        if (row < 14) {
            uint32_t x = TELE_X;
            if (row == 0) {
                fb_draw_string(x, y, values[row], FB_EARTHSHINE,
                               FB_DEEP_SPACE, 1);
            } else if (row == 1 || row == 12) {
                fb_draw_string(x, y, values[row], FB_CRATER,
                               FB_DEEP_SPACE, 1);
            } else {
                x = fb_draw_string(x, y, labels[row], FB_CRATER,
                                   FB_DEEP_SPACE, 1);
                fb_draw_string(x, y, values[row], FB_REGOLITH,
                               FB_DEEP_SPACE, 1);
            }
            serial_puts(labels[row]);
            serial_puts(values[row]);
        }
        serial_putc('\n');
    }

    /* Bright-star sparkle overlays. */
    static const struct { uint32_t col; uint32_t row; uint32_t color; } sparkles[] = {
        {17, 0, FB_AMBER},
        {0, 2, FB_EARTHSHINE},
        {35, 4, FB_EARTHSHINE},
    };
    for (size_t i = 0; i < sizeof(sparkles) / sizeof(sparkles[0]); i++) {
        uint32_t cx = START_X + sparkles[i].col * CHAR_W + 4;
        uint32_t cy = start_y + sparkles[i].row * LINE_H + 8;
        draw_sparkle(cx, cy, sparkles[i].color);
    }

    /* --- palette strip --- */
    static const struct { uint32_t color; const char *name; } swatches[5] = {
        {FB_DEEP_SPACE, "Void"},
        {FB_REGOLITH, "Regolith"},
        {FB_CRATER, "Crater"},
        {FB_EARTHSHINE, "Earthshine"},
        {FB_AMBER, "Amber"},
    };
    uint32_t pal_y = start_y + ART_ROWS * LINE_H + PALETTE_GAP;
    for (uint32_t i = 0; i < 5; i++) {
        uint32_t x = START_X + i * (88u + 12u);
        if (swatches[i].color == FB_DEEP_SPACE) {
            fb_fill_rect(x, pal_y, 88, PALETTE_H, FB_CRATER);
            fb_fill_rect(x + 2, pal_y + 2, 84, PALETTE_H - 4, FB_DEEP_SPACE);
        } else {
            fb_fill_rect(x, pal_y, 88, PALETTE_H, swatches[i].color);
        }
        fb_draw_string(x, pal_y + PALETTE_H + 4, swatches[i].name,
                       FB_CRATER, FB_DEEP_SPACE, 1);
    }
    serial_puts("palette: Void Regolith Crater Earthshine Amber\n");

    shell_set_cursor(START_X, pal_y + PALETTE_H + 4u + LINE_H + LINE_H);
}
