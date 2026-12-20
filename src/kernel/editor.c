#include "editor.h"
#include "shell.h"
#include "string.h"
#include "../drivers/framebuffer.h"
#include "../drivers/keyboard.h"
#include "../drivers/serial.h"
#include "../mm/heap.h"

#define EDITOR_TOP 40u
#define BAR_H 32u
#define LINE_H 16u
#define CHAR_W 8u
#define TEXT_X 16u

struct editor_state {
    char *buf;
    uint64_t len;
    uint64_t cap;
    uint64_t pos;          /* cursor byte index, 0..len */
    uint64_t scroll_line;  /* first visible line (0-based) */
    uint64_t view_col;     /* first visible column (0-based) */
    int modified;
};

static int ensure_capacity(struct editor_state *st, uint64_t needed)
{
    if (needed <= st->cap)
        return 1;
    uint64_t new_cap = st->cap ? st->cap : 64;
    while (new_cap < needed)
        new_cap *= 2;
    char *fresh = kmalloc((size_t)new_cap);
    if (!fresh)
        return 0;
    memcpy(fresh, st->buf, (size_t)st->len);
    kfree(st->buf);
    st->buf = fresh;
    st->cap = new_cap;
    return 1;
}

static uint64_t find_line_start(const struct editor_state *st, uint64_t idx)
{
    while (idx > 0 && st->buf[idx - 1] != '\n')
        idx--;
    return idx;
}

static uint64_t find_line_end(const struct editor_state *st, uint64_t start)
{
    uint64_t idx = start;
    while (idx < st->len && st->buf[idx] != '\n')
        idx++;
    return idx;
}

static void cursor_line_col(const struct editor_state *st,
                            uint64_t *line_out, uint64_t *col_out,
                            uint64_t *line_start_out)
{
    uint64_t line = 1;
    uint64_t start = 0;
    for (uint64_t i = 0; i < st->pos; i++) {
        if (st->buf[i] == '\n') {
            line++;
            start = i + 1;
        }
    }
    *line_out = line;
    *col_out = st->pos - start + 1;
    *line_start_out = start;
}

static void insert_char(struct editor_state *st, char c)
{
    if (!ensure_capacity(st, st->len + 1))
        return;
    memmove(st->buf + st->pos + 1, st->buf + st->pos,
            (size_t)(st->len - st->pos));
    st->buf[st->pos] = c;
    st->len++;
    st->pos++;
    st->modified = 1;
}

static void delete_backspace(struct editor_state *st)
{
    if (st->pos == 0)
        return;
    memmove(st->buf + st->pos - 1, st->buf + st->pos,
            (size_t)(st->len - st->pos));
    st->len--;
    st->pos--;
    st->modified = 1;
}

static void delete_forward(struct editor_state *st)
{
    if (st->pos >= st->len)
        return;
    memmove(st->buf + st->pos, st->buf + st->pos + 1,
            (size_t)(st->len - st->pos - 1));
    st->len--;
    st->modified = 1;
}

static void move_up(struct editor_state *st)
{
    uint64_t line, col, start;
    cursor_line_col(st, &line, &col, &start);
    (void)line;
    if (start == 0)
        return;
    uint64_t col_offset = st->pos - start;
    uint64_t prev_end = start - 1; /* index of the '\n' */
    uint64_t prev_start = find_line_start(st, prev_end);
    uint64_t target = prev_start + col_offset;
    st->pos = target > prev_end ? prev_end : target;
}

static void move_down(struct editor_state *st)
{
    uint64_t line, col, start;
    cursor_line_col(st, &line, &col, &start);
    (void)line;
    uint64_t col_offset = st->pos - start;
    uint64_t end = find_line_end(st, start);
    if (end >= st->len)
        return;
    uint64_t next_start = end + 1;
    uint64_t next_end = find_line_end(st, next_start);
    uint64_t target = next_start + col_offset;
    st->pos = target > next_end ? next_end : target;
}

static void render(struct editor_state *st, const char *path)
{
    const struct framebuffer_info *fb = framebuffer_get();
    uint32_t rows = (fb->height - EDITOR_TOP - BAR_H) / LINE_H;
    uint32_t cols = (fb->width - 2 * TEXT_X) / CHAR_W;
    if (rows == 0 || cols == 0)
        return;

    uint64_t cur_line, cur_col, cur_start;
    cursor_line_col(st, &cur_line, &cur_col, &cur_start);
    uint64_t col0 = cur_col - 1;

    if (cur_line - 1 < st->scroll_line)
        st->scroll_line = cur_line - 1;
    if (cur_line - 1 >= st->scroll_line + rows)
        st->scroll_line = cur_line - rows;
    if (col0 < st->view_col)
        st->view_col = col0;
    if (col0 >= st->view_col + cols)
        st->view_col = col0 - cols + 1;

    fb_clear(FB_DEEP_SPACE);

    /* Visible text lines. */
    uint64_t line_index = 0;
    uint64_t line_start = 0;
    for (;;) {
        uint64_t line_end = find_line_end(st, line_start);
        if (line_index >= st->scroll_line &&
            line_index < st->scroll_line + rows) {
            uint64_t screen_y = EDITOR_TOP + (line_index - st->scroll_line) * LINE_H;
            uint64_t seg_start = line_start + st->view_col;
            if (seg_start > line_end)
                seg_start = line_end;
            uint64_t seg_len = line_end - seg_start;
            if (seg_len > cols)
                seg_len = cols;
            char tmp[128];
            if (seg_len >= sizeof(tmp))
                seg_len = sizeof(tmp) - 1;
            memcpy(tmp, st->buf + seg_start, (size_t)seg_len);
            tmp[seg_len] = '\0';
            if (seg_len > 0)
                fb_draw_string(TEXT_X, (uint32_t)screen_y, tmp,
                               FB_REGOLITH, FB_DEEP_SPACE, 1);
        }
        if (line_end >= st->len)
            break;
        line_index++;
        line_start = line_end + 1;
    }

    /* Cursor cell: off-white block, char (or space at EOL/EOF)
     * drawn black on it. */
    uint32_t cx = TEXT_X + (uint32_t)(col0 - st->view_col) * CHAR_W;
    uint32_t cy = EDITOR_TOP + (uint32_t)(cur_line - 1 - st->scroll_line) * LINE_H;
    fb_fill_rect(cx, cy, CHAR_W, LINE_H, FB_REGOLITH);
    char cursor_char = ' ';
    if (st->pos < st->len && st->buf[st->pos] != '\n')
        cursor_char = st->buf[st->pos];
    char cs[2] = {cursor_char, '\0'};
    fb_draw_string(cx, cy, cs, FB_DEEP_SPACE, FB_REGOLITH, 1);

    /* Top bar: EDIT <path> [+] */
    fb_fill_rect(0, 0, fb->width, BAR_H, FB_EARTHSHINE);
    uint32_t x = fb_draw_string(TEXT_X, 8, "EDIT ", FB_DEEP_SPACE, FB_EARTHSHINE, 1);
    x = fb_draw_string(x, 8, path, FB_DEEP_SPACE, FB_EARTHSHINE, 1);
    if (st->modified)
        fb_draw_string(x, 8, " [+]", FB_DEEP_SPACE, FB_EARTHSHINE, 1);

    /* Bottom bar: Ln/Col + key hints */
    uint32_t by = fb->height - BAR_H;
    fb_fill_rect(0, by, fb->width, BAR_H, FB_EARTHSHINE);
    x = fb_draw_string(TEXT_X, by + 8, "Ln ", FB_DEEP_SPACE, FB_EARTHSHINE, 1);
    x = fb_draw_uint_dec(x, by + 8, cur_line, FB_DEEP_SPACE, FB_EARTHSHINE, 1);
    x = fb_draw_string(x, by + 8, "  Col ", FB_DEEP_SPACE, FB_EARTHSHINE, 1);
    x = fb_draw_uint_dec(x, by + 8, cur_col, FB_DEEP_SPACE, FB_EARTHSHINE, 1);
    fb_draw_string(x, by + 8, "   Ctrl+S Save   Ctrl+Q Quit",
                   FB_DEEP_SPACE, FB_EARTHSHINE, 1);
}

void editor_edit(struct ramfs_node *cwd, const char *path,
                 struct ramfs_node *existing)
{
    struct editor_state st;
    memset(&st, 0, sizeof(st));

    uint64_t initial_cap = 64;
    if (existing && existing->size + 1 > initial_cap)
        initial_cap = existing->size + 1;
    st.buf = kmalloc((size_t)initial_cap);
    if (!st.buf) {
        shell_println("edit: out of memory");
        return;
    }
    st.cap = initial_cap;
    if (existing && existing->size > 0) {
        memcpy(st.buf, existing->data, (size_t)existing->size);
        st.len = existing->size;
    }
    st.buf[st.len] = '\0';
    st.pos = 0;

    render(&st, path);

    for (;;) {
        int key = keyboard_getkey();

        if (key == 17) { /* Ctrl+Q: exit without saving */
            break;
        } else if (key == 19) { /* Ctrl+S: save */
            if (ramfs_write(cwd, path, st.buf, st.len) == RAMFS_OK) {
                st.modified = 0;
                serial_puts("edit: saved ");
                serial_puts(path);
                serial_printf(" (%u bytes)\n", (unsigned int)st.len);
            } else {
                serial_puts("edit: save failed for ");
                serial_puts(path);
                serial_putc('\n');
            }
            render(&st, path);
        } else if (key == KEY_LEFT) {
            if (st.pos > 0)
                st.pos--;
            render(&st, path);
        } else if (key == KEY_RIGHT) {
            if (st.pos < st.len)
                st.pos++;
            render(&st, path);
        } else if (key == KEY_UP) {
            move_up(&st);
            render(&st, path);
        } else if (key == KEY_DOWN) {
            move_down(&st);
            render(&st, path);
        } else if (key == KEY_DELETE) {
            delete_forward(&st);
            render(&st, path);
        } else if (key == '\b' || key == 127) {
            delete_backspace(&st);
            render(&st, path);
        } else if (key == '\n' || key == '\r') {
            insert_char(&st, '\n');
            render(&st, path);
        } else if (key == '\t') {
            insert_char(&st, ' ');
            insert_char(&st, ' ');
            insert_char(&st, ' ');
            insert_char(&st, ' ');
            render(&st, path);
        } else if (key >= 32 && key < 127) {
            insert_char(&st, (char)key);
            render(&st, path);
        }
        /* other control/special keys are ignored */
    }

    kfree(st.buf);
    shell_clear(); /* fresh screen + Glyph bar for the next prompt */
}
