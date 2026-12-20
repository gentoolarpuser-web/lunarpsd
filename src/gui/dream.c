#include "dream.h"
#include "canvas.h"
#include "../drivers/mouse.h"
#include "../drivers/keyboard.h"
#include "../drivers/framebuffer.h"
#include "../drivers/serial.h"
#include "../cpu/pit.h"
#include "../kernel/shell.h"
#include "../kernel/commands.h"
#include "../kernel/lpkg.h"
#include "../kernel/cpuinfo.h"
#include "../kernel/string.h"
#include "../mm/pmm.h"
#include "../fs/ramfs.h"

#define TOP_BAR_H 28
#define MAX_WINDOWS 6
#define TITLE_H 20
#define TERM_ROWS 24
#define TERM_COLS 80
#define NOTES_MAX 2048
#define NOTES_PATH "/home/dream_notes.txt"
#define LIFE_W 40
#define LIFE_H 20
#define TRANSPARENT 0xFFFFFFFFu

enum app_kind { APP_TERM, APP_FLANER, APP_NOTES, APP_LIFE };

struct window {
    int used;
    enum app_kind app;
    char title[24];
    int x, y, w, h;
    /* terminal */
    char term[TERM_ROWS][TERM_COLS];
    int term_count;
    char input[TERM_COLS];
    int input_len;
    /* notes */
    char notes[NOTES_MAX];
    int notes_len;
    /* life */
    uint8_t cells[LIFE_W * LIFE_H];
    int paused;
};

static struct window windows[MAX_WINDOWS];
static int z_order[MAX_WINDOWS];
static int z_count;
static int focused = -1;
static int tiling = 1;
static int exit_requested;
static struct canvas canvas;

static uint8_t prev_btn;
static int prev_x;
static int prev_y;
static int drag_window = -1;

/* --- top bar buttons --- */
enum { BTN_LAYOUT, BTN_TERM, BTN_FLANER, BTN_NOTES, BTN_LIFE, BTN_EXIT, BTN_COUNT };
struct ui_button { int x, y, w, h; };
static struct ui_button top_buttons[BTN_COUNT];

/* --- text helpers ---------------------------------------------------- */

static void text_clipped(struct canvas *c, int x, int y, int max_w,
                         const char *s, uint32_t fg)
{
    int cx = x;
    for (; *s && cx + 8 <= x + max_w; s++) {
        char one[2] = {*s, '\0'};
        canvas_text(c, cx, y, one, fg, TRANSPARENT, 1);
        cx += 8;
    }
}

static uint32_t append_str(char *buf, uint32_t pos, size_t size, const char *s)
{
    while (*s && pos + 1 < size)
        buf[pos++] = *s++;
    buf[pos] = '\0';
    return pos;
}

static uint32_t append_unsigned(char *buf, uint32_t pos, size_t size, unsigned value)
{
    char tmp[16];
    int n = 0;
    if (value == 0)
        tmp[n++] = '0';
    while (value) {
        tmp[n++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (n > 0 && pos + 1 < size)
        buf[pos++] = tmp[--n];
    buf[pos] = '\0';
    return pos;
}

/* --- terminal app ---------------------------------------------------- */

static struct window *sink_window;
static int sink_esc;

static void term_scroll(struct window *win)
{
    memmove(win->term[0], win->term[1], sizeof(win->term[0]) * (TERM_ROWS - 1));
    win->term[TERM_ROWS - 1][0] = '\0';
    win->term_count = TERM_ROWS;
}

static void term_newline(struct window *win)
{
    win->term_count++;
    if (win->term_count > TERM_ROWS) {
        term_scroll(win);
        return;
    }
    win->term[win->term_count - 1][0] = '\0';
}

static void term_put(struct window *win, char ch)
{
    if (win->term_count == 0)
        term_newline(win);
    char *line = win->term[win->term_count - 1];
    size_t len = strlen(line);
    if (len + 1 < TERM_COLS) {
        line[len] = ch;
        line[len + 1] = '\0';
    }
}

static void term_print(struct window *win, const char *s)
{
    for (; *s; s++) {
        if (*s == '\n')
            term_newline(win);
        else
            term_put(win, *s);
    }
}

static void term_sink(char ch)
{
    struct window *win = sink_window;
    if (!win)
        return;
    serial_putc(ch); /* mirror to serial for observability */
    if (sink_esc == 1) {
        sink_esc = (ch == '[') ? 2 : 0;
        return;
    }
    if (sink_esc == 2) {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'))
            sink_esc = 0;
        return;
    }
    if (ch == 27) {
        sink_esc = 1;
        return;
    }
    if (ch == '\n') {
        term_newline(win);
        return;
    }
    if (ch == '\r')
        return;
    term_put(win, ch);
}

static int term_command_blocked(const char *cmd)
{
    static const char *const blocked[] = {
        "dream", "gui", "edit", "life", "flaner", "panic", "reboot",
    };
    for (size_t i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++)
        if (strcmp(cmd, blocked[i]) == 0)
            return 1;
    return 0;
}

static void term_execute(struct window *win)
{
    term_print(win, "lunar> ");
    term_print(win, win->input);
    term_print(win, "\n");

    char first[32];
    uint32_t n = 0;
    while (win->input[n] && win->input[n] != ' ' && n < sizeof(first) - 1) {
        first[n] = win->input[n];
        n++;
    }
    first[n] = '\0';

    if (strcmp(first, "clear") == 0) {
        win->term_count = 0;
        win->term[0][0] = '\0';
        term_newline(win);
    } else if (term_command_blocked(first)) {
        term_print(win, "not available inside the terminal window\n");
    } else {
        sink_window = win;
        sink_esc = 0;
        shell_set_output(term_sink);
        commands_execute(win->input);
        shell_set_output(0);
        sink_window = 0;
    }
    win->input[0] = '\0';
    win->input_len = 0;
}

static void draw_term(struct canvas *c, struct window *win)
{
    int x = win->x + 6;
    int y = win->y + TITLE_H + 4;
    int max_rows = (win->h - TITLE_H - 8) / 16;
    if (max_rows > TERM_ROWS)
        max_rows = TERM_ROWS;
    int start = win->term_count > max_rows ? win->term_count - max_rows : 0;
    int drawn = 0;
    for (int r = start; r < win->term_count && drawn < max_rows; r++, drawn++)
        text_clipped(c, x, y + drawn * 16, win->w - 12, win->term[r], FB_REGOLITH);

    /* prompt + current input */
    int py = y + drawn * 16;
    if (py + 16 <= win->y + win->h) {
        char prompt[TERM_COLS + 8];
        uint32_t p = 0;
        const char *pre = "lunar> ";
        while (*pre && p < sizeof(prompt) - 1)
            prompt[p++] = *pre++;
        for (int i = 0; i < win->input_len && p < sizeof(prompt) - 2; i++)
            prompt[p++] = win->input[i];
        prompt[p++] = '_';
        prompt[p] = '\0';
        text_clipped(c, x, py, win->w - 12, prompt, FB_EARTHSHINE);
    }
}

/* --- flaner monitor app ---------------------------------------------- */

static void draw_flaner_app(struct canvas *c, struct window *win)
{
    int x = win->x + 8;
    int y = win->y + TITLE_H + 6;
    int max_w = win->w - 16;

    struct cpu_info cpu;
    cpu_info_get(&cpu);

    text_clipped(c, x, y, max_w, "LUNAR SYSTEM MONITOR", FB_EARTHSHINE); y += 20;
    text_clipped(c, x, y, max_w, "-------------------", FB_CRATER); y += 20;
    text_clipped(c, x, y, max_w, "CPU", FB_CRATER); y += 16;
    text_clipped(c, x, y, max_w, cpu.vendor, FB_REGOLITH); y += 16;
    text_clipped(c, x, y, max_w, cpu.brand[0] ? cpu.brand : "(unknown)", FB_REGOLITH); y += 22;

    uint64_t usable = pmm_usable_frame_count();
    uint64_t free_frames = pmm_free_frame_count();
    uint64_t used_mib = ((usable - free_frames) * 4096u) >> 20;
    uint64_t total_mib = (usable * 4096u) >> 20;

    text_clipped(c, x, y, max_w, "RAM", FB_CRATER); y += 16;
    int bar_w = max_w < 240 ? max_w : 240;
    canvas_rect(c, x, y, bar_w, 12, FB_CRATER);
    if (total_mib > 0)
        canvas_fill(c, x + 1, y + 1,
                    (int)((bar_w - 2) * used_mib / total_mib), 10, FB_EARTHSHINE);
    y += 18;
    char buf[96];
    {
        uint32_t p = 0;
        p = append_unsigned(buf, p, sizeof(buf), (unsigned)used_mib);
        p = append_str(buf, p, sizeof(buf), " / ");
        p = append_unsigned(buf, p, sizeof(buf), (unsigned)total_mib);
        append_str(buf, p, sizeof(buf), " MiB");
    }
    text_clipped(c, x, y, max_w, buf, FB_REGOLITH); y += 22;

    text_clipped(c, x, y, max_w, "PACKAGES (lpkg)", FB_CRATER); y += 16;
    {
        uint32_t p = 0;
        char b2[96];
        p = append_unsigned(b2, p, sizeof(b2), (unsigned)lpkg_installed_count());
        p = append_str(b2, p, sizeof(b2), " installed / ");
        p = append_unsigned(b2, p, sizeof(b2), (unsigned)lpkg_repo_count());
        append_str(b2, p, sizeof(b2), " repo");
        text_clipped(c, x, y, max_w, b2, FB_REGOLITH);
    }
    y += 22;

    text_clipped(c, x, y, max_w, "UPTIME", FB_CRATER); y += 16;
    {
        char b3[48];
        uint32_t p = 0;
        p = append_unsigned(b3, p, sizeof(b3), (unsigned)(pit_ticks() / 100));
        append_str(b3, p, sizeof(b3), " s");
        text_clipped(c, x, y, max_w, b3, FB_REGOLITH);
    }
}

/* --- notes app ------------------------------------------------------- */

static void notes_load(struct window *win)
{
    struct ramfs_node *node = ramfs_resolve(ramfs_root(), NOTES_PATH);
    win->notes_len = 0;
    if (node && ramfs_is_file(node)) {
        win->notes_len = node->size < NOTES_MAX - 1 ? (int)node->size : NOTES_MAX - 1;
        memcpy(win->notes, node->data, (size_t)win->notes_len);
    }
    win->notes[win->notes_len] = '\0';
}

static void notes_save(struct window *win)
{
    ramfs_write(ramfs_root(), NOTES_PATH, win->notes, (uint64_t)win->notes_len);
    serial_puts("dream: notes saved\n");
}

static void draw_notes(struct canvas *c, struct window *win)
{
    int x = win->x + 8;
    int y = win->y + TITLE_H + 6;
    int max_w = win->w - 16;
    int max_rows = (win->h - TITLE_H - 24) / 16;

    text_clipped(c, x, y, max_w, "Ctrl+S: save   (backed by ramfs)", FB_CRATER);
    y += 20;

    int col = 0;
    int row = 0;
    for (int i = 0; i < win->notes_len && row < max_rows; i++) {
        char ch = win->notes[i];
        if (ch == '\n') {
            row++;
            col = 0;
            continue;
        }
        if (col >= max_w / 8) {
            row++;
            col = 0;
        }
        if (row >= max_rows)
            break;
        char one[2] = {ch, '\0'};
        canvas_text(c, x + col * 8, y + row * 16, one, FB_REGOLITH, TRANSPARENT, 1);
        col++;
    }
    if (row < max_rows)
        canvas_fill(c, x + col * 8, y + row * 16, 8, 14, FB_EARTHSHINE);
}

/* --- life app -------------------------------------------------------- */

static void life_randomize(struct window *win)
{
    uint64_t seed = pit_ticks() * 2654435761u + (uint64_t)(uintptr_t)win;
    for (int i = 0; i < LIFE_W * LIFE_H; i++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        win->cells[i] = ((seed >> 33) % 100) < 30;
    }
}

static void life_step(struct window *win)
{
    static uint8_t next[LIFE_W * LIFE_H];
    for (int y = 0; y < LIFE_H; y++) {
        for (int x = 0; x < LIFE_W; x++) {
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    if (!dx && !dy)
                        continue;
                    int nx = (x + dx + LIFE_W) % LIFE_W;
                    int ny = (y + dy + LIFE_H) % LIFE_H;
                    n += win->cells[ny * LIFE_W + nx];
                }
            uint8_t alive = win->cells[y * LIFE_W + x];
            next[y * LIFE_W + x] = alive ? (n == 2 || n == 3) : (n == 3);
        }
    }
    memcpy(win->cells, next, sizeof(next));
}

static void draw_life(struct canvas *c, struct window *win)
{
    int x = win->x + 6;
    int y = win->y + TITLE_H + 4;
    int max_w = win->w - 12;
    int max_h = win->h - TITLE_H - 8;
    int cell = 4;
    int cols = max_w / cell < LIFE_W ? max_w / cell : LIFE_W;
    int rows = max_h / cell < LIFE_H ? max_h / cell : LIFE_H;

    text_clipped(c, x, y, max_w,
                 win->paused ? "LIFE  [paused]  space:step r:random"
                             : "LIFE  [running] space:pause r:random",
                 FB_CRATER);
    y += 16;
    rows -= 1;
    for (int gy = 0; gy < rows; gy++)
        for (int gx = 0; gx < cols; gx++)
            if (win->cells[gy * LIFE_W + gx])
                canvas_fill(c, x + gx * cell, y + gy * cell, cell - 1, cell - 1,
                            FB_EARTHSHINE);
}

/* --- window management ----------------------------------------------- */

static void focus_window(int index)
{
    int pos = -1;
    for (int i = 0; i < z_count; i++)
        if (z_order[i] == index)
            pos = i;
    if (pos < 0)
        return;
    for (int i = pos; i < z_count - 1; i++)
        z_order[i] = z_order[i + 1];
    z_order[z_count - 1] = index;
    focused = index;
}

static void spawn_window(enum app_kind app)
{
    int slot = -1;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (!windows[i].used) {
            slot = i;
            break;
        }
    if (slot < 0 || z_count >= MAX_WINDOWS) {
        serial_puts("dream: window limit reached\n");
        return;
    }
    struct window *win = &windows[slot];
    memset(win, 0, sizeof(*win));
    win->used = 1;
    win->app = app;
    win->x = 80;
    win->y = 80;
    win->w = 480;
    win->h = 320;
    switch (app) {
    case APP_TERM:
        memcpy(win->title, "Lunar Terminal", 15);
        term_newline(win);
        term_print(win, "Lunar Terminal -- commands run in Ring 0 shell\n");
        break;
    case APP_FLANER:
        memcpy(win->title, "Flaner Monitor", 15);
        break;
    case APP_NOTES:
        memcpy(win->title, "Lunar Notes", 12);
        notes_load(win);
        break;
    case APP_LIFE:
        memcpy(win->title, "Life Canvas", 12);
        life_randomize(win);
        break;
    }
    z_order[z_count++] = slot;
    focused = slot;
    serial_puts("dream: spawn ");
    serial_puts(win->title);
    serial_putc('\n');
}

static void close_window(int index)
{
    if (index < 0 || !windows[index].used)
        return;
    windows[index].used = 0;
    int pos = -1;
    for (int i = 0; i < z_count; i++)
        if (z_order[i] == index)
            pos = i;
    if (pos >= 0) {
        for (int i = pos; i < z_count - 1; i++)
            z_order[i] = z_order[i + 1];
        z_count--;
    }
    focused = z_count > 0 ? z_order[z_count - 1] : -1;
    serial_puts("dream: closed window\n");
}

static void apply_tiling(void)
{
    if (!tiling || z_count == 0)
        return;
    int area_y = TOP_BAR_H;
    int area_w = (int)canvas.width;
    int area_h = (int)canvas.height - TOP_BAR_H;
    int cols = 1;
    while (cols * cols < z_count)
        cols++;
    int rows = (z_count + cols - 1) / cols;
    int gap = 4;
    int cell_w = (area_w - gap * (cols + 1)) / cols;
    int cell_h = (area_h - gap * (rows + 1)) / rows;
    for (int i = 0; i < z_count; i++) {
        int r = i / cols, c = i % cols;
        struct window *win = &windows[z_order[i]];
        win->x = gap + c * (cell_w + gap);
        win->y = area_y + gap + r * (cell_h + gap);
        win->w = cell_w;
        win->h = cell_h;
    }
}

static void draw_window(struct canvas *c, struct window *win, int is_focused)
{
    uint32_t border = is_focused ? FB_EARTHSHINE : FB_CRATER;
    uint32_t title_bg = is_focused ? 0x101826u : 0x0B0F15u;

    canvas_fill(c, win->x, win->y, win->w, win->h, FB_DEEP_SPACE);
    canvas_rect(c, win->x, win->y, win->w, win->h, border);
    canvas_fill(c, win->x + 1, win->y + 1, win->w - 2, TITLE_H - 1, title_bg);
    canvas_fill(c, win->x + 1, win->y + TITLE_H, win->w - 2, 1, border);

    text_clipped(c, win->x + 6, win->y + 3, win->w - 30, win->title,
                 is_focused ? FB_EARTHSHINE : FB_REGOLITH);

    /* [X] close button */
    int bx = win->x + win->w - 20;
    canvas_rect(c, bx, win->y + 4, 14, 12, FB_CRATER);
    text_clipped(c, bx + 4, win->y + 3, 12, "x", FB_AMBER);

    switch (win->app) {
    case APP_TERM: draw_term(c, win); break;
    case APP_FLANER: draw_flaner_app(c, win); break;
    case APP_NOTES: draw_notes(c, win); break;
    case APP_LIFE: draw_life(c, win); break;
    }
}

/* --- top bar --------------------------------------------------------- */

static void layout_top_bar(void)
{
    int x = 8 + 10 * 8 + 16; /* after the "LunarDream" title */
    for (int i = 0; i < BTN_COUNT; i++) {
        int w = 56;
        if (i == BTN_LAYOUT) w = 64;
        top_buttons[i].x = x;
        top_buttons[i].y = 4;
        top_buttons[i].w = w;
        top_buttons[i].h = 20;
        x += w + 6;
    }
    /* Exit pinned to the right edge. */
    top_buttons[BTN_EXIT].x = (int)canvas.width - 8 - 56;
}

static void draw_top_bar(struct canvas *c)
{
    canvas_fill(c, 0, 0, (int)c->width, TOP_BAR_H, 0x0B1220u);
    canvas_fill(c, 0, TOP_BAR_H - 1, (int)c->width, 1, FB_CRATER);

    canvas_text(c, 8, 6, "LunarDream", FB_EARTHSHINE, TRANSPARENT, 1);

    static const char *const labels[BTN_COUNT] = {
        "LAYOUT", "Term", "Flaner", "Notes", "Life", "Exit",
    };
    for (int i = 0; i < BTN_COUNT; i++) {
        struct ui_button *b = &top_buttons[i];
        uint32_t color = FB_REGOLITH;
        if (i == BTN_LAYOUT) color = FB_AMBER;
        if (i == BTN_EXIT) color = FB_AMBER;
        canvas_fill(c, b->x, b->y, b->w, b->h, 0x111A2Bu);
        canvas_rect(c, b->x, b->y, b->w, b->h, FB_CRATER);
        if (i == BTN_LAYOUT) {
            canvas_text(c, b->x + 4, b->y + 2, tiling ? "[TILE]" : "[FLOAT]",
                        color, TRANSPARENT, 1);
        } else {
            canvas_text(c, b->x + 4, b->y + 2, labels[i], color, TRANSPARENT, 1);
        }
    }

    /* Uptime + RAM between the layout button and the launchers. */
    {
        uint64_t usable = pmm_usable_frame_count();
        uint64_t free_frames = pmm_free_frame_count();
        uint64_t used_mib = ((usable - free_frames) * 4096u) >> 20;
        uint64_t total_mib = (usable * 4096u) >> 20;
        int x = top_buttons[BTN_LAYOUT].x + top_buttons[BTN_LAYOUT].w + 10;
        int y = 6;
        char b1[32], b2[48];
        uint32_t p = 0;
        p = append_str(b1, p, sizeof(b1), "up ");
        p = append_unsigned(b1, p, sizeof(b1), (unsigned)(pit_ticks() / 100));
        append_str(b1, p, sizeof(b1), "s");
        canvas_text(c, x, y, b1, FB_CRATER, TRANSPARENT, 1);
        x += (int)strlen(b1) * 8 + 12;
        p = 0;
        p = append_str(b2, p, sizeof(b2), "RAM ");
        p = append_unsigned(b2, p, sizeof(b2), (unsigned)used_mib);
        p = append_str(b2, p, sizeof(b2), "/");
        p = append_unsigned(b2, p, sizeof(b2), (unsigned)total_mib);
        append_str(b2, p, sizeof(b2), "M");
        canvas_text(c, x, y, b2, FB_CRATER, TRANSPARENT, 1);
    }
}

/* --- mouse ----------------------------------------------------------- */

static int inside(struct ui_button *b, int x, int y)
{
    return x >= b->x && y >= b->y && x < b->x + b->w && y < b->y + b->h;
}

/* Returns 1 when the pointer/buttons/window geometry changed (the
 * caller re-blits at a capped cadence). The IRQ 12 handler itself
 * only updates the mouse state + dirty flag; no rendering happens
 * in interrupt context. */
static int handle_mouse(void)
{
    struct mouse_state ms;
    mouse_get_state(&ms);
    /* Edge-triggered buttons: bit 0 = Left, bit 1 = Right. */
    uint8_t cur_btn = (uint8_t)((ms.left & 1) | ((ms.right & 1) << 1));
    int left_pressed = (cur_btn & 1) && !(prev_btn & 1);
    int left_held = (cur_btn & 1) != 0;
    int left_released = !(cur_btn & 1) && (prev_btn & 1);
    int changed = left_pressed || left_released;

    if (left_pressed) {
        serial_printf("dream: click %d %d\n", ms.x, ms.y);
        if (inside(&top_buttons[BTN_EXIT], ms.x, ms.y)) {
            exit_requested = 1;
        } else if (inside(&top_buttons[BTN_LAYOUT], ms.x, ms.y)) {
            tiling = !tiling;
            serial_printf("dream: layout %s\n", tiling ? "TILE" : "FLOAT");
        } else if (inside(&top_buttons[BTN_TERM], ms.x, ms.y)) {
            spawn_window(APP_TERM);
        } else if (inside(&top_buttons[BTN_FLANER], ms.x, ms.y)) {
            spawn_window(APP_FLANER);
        } else if (inside(&top_buttons[BTN_NOTES], ms.x, ms.y)) {
            spawn_window(APP_NOTES);
        } else if (inside(&top_buttons[BTN_LIFE], ms.x, ms.y)) {
            spawn_window(APP_LIFE);
        } else if (ms.y >= TOP_BAR_H) {
            for (int i = z_count - 1; i >= 0; i--) {
                struct window *win = &windows[z_order[i]];
                if (ms.x < win->x || ms.y < win->y ||
                    ms.x >= win->x + win->w || ms.y >= win->y + win->h)
                    continue;
                int idx = z_order[i]; /* focus reorders z_order */
                focus_window(idx);
                int bx = win->x + win->w - 20;
                if (ms.x >= bx && ms.x < bx + 14 &&
                    ms.y >= win->y + 4 && ms.y < win->y + 16) {
                    close_window(idx);
                } else if (ms.y < win->y + TITLE_H || keyboard_alt_held()) {
                    if (tiling) {
                        tiling = 0;
                        serial_printf("dream: layout %s\n", "FLOAT");
                    }
                    drag_window = idx;
                }
                break;
            }
        }
    }
    if (left_released)
        drag_window = -1;
    /* While the button is held, drag by the frame delta - never by
     * re-firing the click path. */
    if (left_held && drag_window >= 0 && windows[drag_window].used) {
        struct window *win = &windows[drag_window];
        int dx = ms.x - prev_x;
        int dy = ms.y - prev_y;
        if (dx != 0 || dy != 0) {
            win->x += dx;
            win->y += dy;
            if (win->x < 0) win->x = 0;
            if (win->y < TOP_BAR_H) win->y = TOP_BAR_H;
            if (win->x + win->w > (int)canvas.width) win->x = (int)canvas.width - win->w;
            if (win->y + win->h > (int)canvas.height) win->y = (int)canvas.height - win->h;
            changed = 1;
        }
    }
    prev_btn = cur_btn;
    prev_x = ms.x;
    prev_y = ms.y;
    return changed;
}

/* --- keyboard -------------------------------------------------------- */

static void alt_action(int scancode)
{
    switch (scancode) {
    case 0x1C: /* Enter */
        spawn_window(APP_TERM);
        break;
    case 0x10: /* Q */
        close_window(focused);
        break;
    case 0x0F: { /* Tab */
        if (z_count > 1) {
            int pos = -1;
            for (int i = 0; i < z_count; i++)
                if (z_order[i] == focused)
                    pos = i;
            int next = (pos + 1) % z_count;
            focus_window(z_order[next]);
            serial_printf("dream: focus %d\n", focused);
        }
        break;
    }
    case 0x14: /* T */
        tiling = !tiling;
        serial_printf("dream: layout %s\n", tiling ? "TILE" : "FLOAT");
        break;
    default:
        break;
    }
}

static void alt_shift_action(int scancode)
{
    if (scancode == 0x12) /* E */
        exit_requested = 1;
}

static void window_key(int key)
{
    if (focused < 0 || !windows[focused].used)
        return;
    struct window *win = &windows[focused];

    switch (win->app) {
    case APP_TERM:
        if (key == '\n' || key == '\r') {
            term_execute(win);
        } else if (key == '\b' || key == 127) {
            if (win->input_len > 0)
                win->input[--win->input_len] = '\0';
        } else if (key >= 32 && key < 127 && win->input_len < TERM_COLS - 2) {
            win->input[win->input_len++] = (char)key;
            win->input[win->input_len] = '\0';
        }
        break;
    case APP_NOTES:
        if (key == 19) { /* Ctrl+S */
            notes_save(win);
        } else if (key == '\b' || key == 127) {
            if (win->notes_len > 0)
                win->notes_len--;
            win->notes[win->notes_len] = '\0';
        } else if (key == '\n' || key == '\r') {
            if (win->notes_len < NOTES_MAX - 1)
                win->notes[win->notes_len++] = '\n';
            win->notes[win->notes_len] = '\0';
        } else if (key >= 32 && key < 127 && win->notes_len < NOTES_MAX - 1) {
            win->notes[win->notes_len++] = (char)key;
            win->notes[win->notes_len] = '\0';
        }
        break;
    case APP_LIFE:
        if (key == ' ') {
            win->paused = !win->paused;
            if (win->paused)
                life_step(win);
        } else if (key == 'r') {
            life_randomize(win);
        } else if (key == 's') {
            life_step(win);
        }
        break;
    default:
        break;
    }
}

static void handle_key(int key)
{
    if (key >= KEY_ALT_SHIFT_BASE) {
        alt_shift_action(key - KEY_ALT_SHIFT_BASE);
    } else if (key >= KEY_ALT_BASE) {
        alt_action(key - KEY_ALT_BASE);
    } else {
        window_key(key);
    }
}

/* --- animation + compose --------------------------------------------- */

/* Returns 1 if any animation advanced (so the caller redraws). */
static int animate(void)
{
    static uint64_t last_life;
    if (pit_ticks() - last_life < 8)
        return 0;
    last_life = pit_ticks();
    int stepped = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].used && windows[i].app == APP_LIFE && !windows[i].paused) {
            life_step(&windows[i]);
            stepped = 1;
        }
    return stepped;
}

static void draw_starfield(struct canvas *c)
{
    static int initialized;
    static int sx[140], sy[140];
    static uint32_t scolor[140];
    if (!initialized) {
        uint64_t seed = 0x5EED1234u;
        for (int i = 0; i < 140; i++) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            sx[i] = (int)((seed >> 20) % c->width);
            sy[i] = (int)((seed >> 40) % c->height);
            uint32_t pick = (uint32_t)(seed >> 8) % 10;
            scolor[i] = pick < 6 ? FB_CRATER : pick < 9 ? FB_REGOLITH : FB_EARTHSHINE;
        }
        initialized = 1;
    }
    for (int i = 0; i < 140; i++)
        canvas_pixel(c, sx[i], sy[i], scolor[i]);
}

static void draw_cursor(struct canvas *c)
{
    static const char *const shape[14] = {
        "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X",
        "X......X", "X.......X", "X........X", "X.....XXXX",
        "X..X..X", "X.X X.X", "XX   X.X",
    };
    struct mouse_state ms;
    mouse_get_state(&ms);
    for (int row = 0; row < 14; row++) {
        for (int col = 0; shape[row][col]; col++) {
            char ch = shape[row][col];
            if (ch == 'X')
                canvas_pixel(c, ms.x + col, ms.y + row, FB_REGOLITH);
            else if (ch == '.')
                canvas_pixel(c, ms.x + col, ms.y + row, FB_EARTHSHINE);
        }
    }
}

static void compose(void)
{
    canvas_clear(&canvas, FB_DEEP_SPACE);
    draw_starfield(&canvas);
    if (tiling)
        apply_tiling();
    for (int i = 0; i < z_count; i++)
        draw_window(&canvas, &windows[z_order[i]], z_order[i] == focused);
    draw_top_bar(&canvas);
    draw_cursor(&canvas);
    canvas_present(&canvas);
}

void dream_run(void)
{
    if (canvas_init(&canvas) != 0) {
        shell_println("dream: not enough heap for the back buffer");
        return;
    }
    memset(windows, 0, sizeof(windows));
    z_count = 0;
    focused = -1;
    tiling = 1;
    exit_requested = 0;
    drag_window = -1;
    prev_btn = 0;
    prev_x = prev_y = 0;

    mouse_init();
    mouse_set_sensitivity(3); /* tiny Wayland deltas -> usable speed */
    layout_top_bar();
    serial_puts("dream: entered LunarDream\n");

    spawn_window(APP_TERM);
    spawn_window(APP_FLANER);

    /* Dirty-flag driven: input handlers only update state; one blit
     * happens per changed frame, capped at 50 Hz (2 ticks). */
    uint64_t next_frame = 0;
    int redraw = 1;
    while (!exit_requested) {
        int key;
        while (keyboard_trygetkey(&key)) {
            handle_key(key);
            redraw = 1;
        }
        mouse_poll(); /* absolute pointer, if QEMU exposes VMMouse */
        if (handle_mouse() | mouse_consume_dirty())
            redraw = 1;
        if (animate())
            redraw = 1;

        uint64_t now = pit_ticks();
        if (redraw && now >= next_frame) {
            compose();
            redraw = 0;
            next_frame = now + 2;
        }
        __asm__ volatile ("hlt"); /* wake on the next IRQ */
    }

    canvas_free(&canvas);
    serial_puts("dream: exited to lunar-sh\n");
    shell_clear();
}
