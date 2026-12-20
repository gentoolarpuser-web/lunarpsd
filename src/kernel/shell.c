#include "shell.h"
#include "commands.h"
#include "../drivers/keyboard.h"
#include "../drivers/framebuffer.h"
#include "../drivers/glyph.h"
#include "../drivers/serial.h"
#include "string.h"

#define SHELL_MARGIN 16u
#define SCROLL_TOP 56u   /* glyph bar stays pinned above this */
#define LINE_H 16u
#define LINE_WIDTH 8u    /* FONT_W at scale 1 */

static uint32_t cursor_x;
static uint32_t cursor_y;
static uint32_t shell_fg = FB_REGOLITH;
static struct ramfs_node *cwd_node;
static char cwd_path[128] = "/";

static void shell_newline(void)
{
    serial_putc('\n');
    cursor_x = SHELL_MARGIN;
    cursor_y += LINE_H;
    const struct framebuffer_info *fb = framebuffer_get();
    if (cursor_y + LINE_H > fb->height - 8) {
        fb_scroll_up(SCROLL_TOP, LINE_H);
        cursor_y -= LINE_H;
    }
}

/* --- minimal ANSI escape interpreter -------------------------------
 * Full-screen TTY applets emit ESC[ sequences. Supported: absolute
 * positioning (H/f), erase display (J) and line (K), relative moves
 * (A/B/C/D), save/restore (s/u) and SGR colours (m) mapped onto the
 * Lunar palette. Unknown sequences are swallowed. Row 1 starts just
 * below the Glyph bar so the bar survives `clear`. */
#define ANSI_TOP 48u /* Glyph bar (12..40) + rule (48) */

static int ansi_state; /* 0 normal, 1 after ESC, 2 inside CSI */
static char ansi_buf[24];
static uint32_t ansi_len;
static uint32_t ansi_saved_x;
static uint32_t ansi_saved_y;

static void ansi_erase_display(long mode)
{
    const struct framebuffer_info *fb = framebuffer_get();
    if (mode == 2) {
        fb_fill_rect(0, ANSI_TOP, fb->width, fb->height - ANSI_TOP,
                     FB_DEEP_SPACE);
        cursor_x = SHELL_MARGIN;
        cursor_y = ANSI_TOP;
    } else if (mode == 0 || mode == -1) {
        fb_fill_rect(cursor_x, cursor_y, fb->width - cursor_x, LINE_H,
                     FB_DEEP_SPACE);
        if (cursor_y + LINE_H < fb->height)
            fb_fill_rect(0, cursor_y + LINE_H, fb->width,
                         fb->height - cursor_y - LINE_H, FB_DEEP_SPACE);
    }
}

static void ansi_erase_line(long mode)
{
    const struct framebuffer_info *fb = framebuffer_get();
    if (mode == 2 || mode == -1) {
        fb_fill_rect(0, cursor_y, fb->width, LINE_H, FB_DEEP_SPACE);
    } else if (mode == 0) {
        fb_fill_rect(cursor_x, cursor_y, fb->width - cursor_x, LINE_H,
                     FB_DEEP_SPACE);
    }
}

static uint32_t ansi_color(long code)
{
    switch (code) {
    case 31: case 33: case 91: case 93: return FB_AMBER;
    case 32: case 34: case 36: case 92: case 94: case 96: return FB_EARTHSHINE;
    case 35: case 37: case 95: case 97: return FB_REGOLITH;
    case 30: case 90: return FB_CRATER;
    default: return FB_REGOLITH;
    }
}

static void ansi_dispatch(char final)
{
    const struct framebuffer_info *fb = framebuffer_get();
    long params[8];
    int nparams = 0;
    const char *s = ansi_buf;
    while (*s && nparams < 8) {
        long value = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            value = value * 10 + (*s - '0');
            s++;
            digits++;
        }
        params[nparams++] = digits ? value : -1;
        if (*s == ';')
            s++;
        else if (*s)
            s++; /* skip private markers like '?' */
    }
    long p0 = nparams > 0 ? params[0] : -1;
    long p1 = nparams > 1 ? params[1] : -1;

    switch (final) {
    case 'H':
    case 'f': {
        long row = p0 > 0 ? p0 : 1;
        long col = p1 > 0 ? p1 : 1;
        cursor_y = ANSI_TOP + (uint32_t)(row - 1) * LINE_H;
        cursor_x = SHELL_MARGIN + (uint32_t)(col - 1) * LINE_WIDTH;
        if (cursor_x + LINE_WIDTH > fb->width)
            cursor_x = fb->width - LINE_WIDTH;
        if (cursor_y + LINE_H > fb->height)
            cursor_y = fb->height - LINE_H;
        break;
    }
    case 'J':
        ansi_erase_display(p0);
        break;
    case 'K':
        ansi_erase_line(p0);
        break;
    case 'A':
        cursor_y = cursor_y > ANSI_TOP + (uint32_t)((p0 > 0 ? p0 : 1) * LINE_H)
                       ? cursor_y - (uint32_t)((p0 > 0 ? p0 : 1) * LINE_H)
                       : ANSI_TOP;
        break;
    case 'B':
        cursor_y += (uint32_t)((p0 > 0 ? p0 : 1) * LINE_H);
        if (cursor_y + LINE_H > fb->height)
            cursor_y = fb->height - LINE_H;
        break;
    case 'C':
        cursor_x += (uint32_t)((p0 > 0 ? p0 : 1) * LINE_WIDTH);
        if (cursor_x + LINE_WIDTH > fb->width)
            cursor_x = fb->width - LINE_WIDTH;
        break;
    case 'D': {
        uint32_t step = (uint32_t)((p0 > 0 ? p0 : 1) * LINE_WIDTH);
        cursor_x = cursor_x > SHELL_MARGIN + step ? cursor_x - step
                                                 : SHELL_MARGIN;
        break;
    }
    case 'm':
        if (nparams == 0 || (nparams == 1 && (p0 == 0 || p0 == -1))) {
            shell_fg = FB_REGOLITH;
        } else {
            for (int i = 0; i < nparams; i++) {
                if (params[i] == 0)
                    shell_fg = FB_REGOLITH;
                else if (params[i] >= 30 && params[i] <= 37)
                    shell_fg = ansi_color(params[i]);
                else if (params[i] >= 90 && params[i] <= 97)
                    shell_fg = ansi_color(params[i]);
            }
        }
        break;
    case 's':
        ansi_saved_x = cursor_x;
        ansi_saved_y = cursor_y;
        break;
    case 'u':
        cursor_x = ansi_saved_x;
        cursor_y = ansi_saved_y;
        break;
    default:
        break; /* h/l (cursor visibility) and anything else: ignore */
    }
}

static shell_output_fn custom_output;

void shell_set_output(shell_output_fn fn)
{
    custom_output = fn;
}

static void shell_putc(char c)
{
    if (custom_output) {
        custom_output(c);
        return;
    }
    if (ansi_state == 1) {
        ansi_state = (c == '[') ? 2 : 0;
        if (ansi_state == 2)
            ansi_len = 0;
        return;
    }
    if (ansi_state == 2) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            ansi_buf[ansi_len] = '\0';
            ansi_dispatch(c);
            ansi_state = 0;
        } else if (ansi_len < sizeof(ansi_buf) - 1) {
            ansi_buf[ansi_len++] = c;
        }
        return;
    }
    if (c == 27) {
        ansi_state = 1;
        return;
    }

    if (c == '\n') {
        shell_newline();
        return;
    }
    if (c == '\r')
        return;
    if (c == '\t') {
        uint32_t spaces = 4u - (((cursor_x - SHELL_MARGIN) / LINE_WIDTH) % 4u);
        for (uint32_t i = 0; i < spaces; i++)
            shell_putc(' ');
        return;
    }

    const struct framebuffer_info *fb = framebuffer_get();
    if (cursor_x + LINE_WIDTH > fb->width - SHELL_MARGIN)
        shell_newline();

    char s[2] = {c, '\0'};
    fb_draw_string(cursor_x, cursor_y, s, shell_fg, FB_DEEP_SPACE, 1);
    serial_putc(c);
    cursor_x += LINE_WIDTH;
}

void shell_print(const char *s)
{
    while (*s)
        shell_putc(*s++);
}

void shell_println(const char *s)
{
    if (s)
        shell_print(s);
    shell_putc('\n');
}

void shell_print_bytes(const void *data, size_t len)
{
    const char *p = data;
    for (size_t i = 0; i < len; i++)
        shell_putc(p[i]);
}

struct ramfs_node *shell_cwd(void)
{
    return cwd_node ? cwd_node : ramfs_root();
}

const char *shell_cwd_path(void)
{
    return cwd_path;
}

int shell_set_cwd(struct ramfs_node *node)
{
    if (!node || !ramfs_is_dir(node))
        return -1;
    char tmp[128];
    if (ramfs_canonical(node, tmp, sizeof(tmp)) != RAMFS_OK)
        return -1;
    memcpy(cwd_path, tmp, strlen(tmp) + 1);
    cwd_node = node;
    return 0;
}

static void shell_print_prompt(void)
{
    uint32_t saved = shell_fg;
    shell_fg = FB_EARTHSHINE; /* prompt is the Earthshine accent */
    shell_print("lunar:");
    shell_print(cwd_path);
    shell_print("> ");
    shell_fg = saved;
}

void shell_get_cursor(uint32_t *x, uint32_t *y)
{
    *x = cursor_x;
    *y = cursor_y;
}

void shell_set_cursor(uint32_t x, uint32_t y)
{
    cursor_x = x;
    cursor_y = y;
}

void shell_print_dec(uint64_t value)
{
    char buf[24];
    int i = 0;
    if (value == 0) {
        shell_putc('0');
        return;
    }
    while (value) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (i > 0)
        shell_putc(buf[--i]);
}

void shell_print_hex(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    shell_print("0x");
    for (int shift = 60; shift >= 0; shift -= 4)
        shell_putc(digits[(value >> shift) & 0xF]);
}

void shell_clear(void)
{
    fb_clear(FB_DEEP_SPACE);
    glyph_draw(); /* preserves the lit-segment count */
    cursor_x = SHELL_MARGIN;
    cursor_y = SCROLL_TOP;
}

#define HISTORY_MAX 16u
#define HISTORY_LINE 128u

static char history[HISTORY_MAX][HISTORY_LINE];
static uint32_t history_count;

static uint32_t prompt_start_x(void)
{
    /* "lunar:" + cwd path + "> " (also 6 chars, like "vezer:") */
    return SHELL_MARGIN + (6u + (uint32_t)strlen(cwd_path) + 2u) * LINE_WIDTH;
}

static void erase_input_from_prompt(void)
{
    const struct framebuffer_info *fb = framebuffer_get();
    uint32_t start = prompt_start_x();
    if (fb->width > start + SHELL_MARGIN)
        fb_fill_rect(start, cursor_y, fb->width - SHELL_MARGIN - start,
                     LINE_H, FB_DEEP_SPACE);
}

/* Redraw line[pos..] at the current cursor, clear any leftovers,
 * and leave the visual cursor at pos. cursor_x must already be
 * prompt_start + pos*8 on entry. */
static void redraw_tail(const char *line, uint32_t len, uint32_t pos)
{
    const struct framebuffer_info *fb = framebuffer_get();
    uint32_t end_x = fb_draw_string(cursor_x, cursor_y, line + pos,
                                    FB_REGOLITH, FB_DEEP_SPACE, 1);
    if (end_x < fb->width - SHELL_MARGIN)
        fb_fill_rect(end_x, cursor_y, fb->width - SHELL_MARGIN - end_x,
                     LINE_H, FB_DEEP_SPACE);
    (void)len;
    cursor_x = prompt_start_x() + pos * LINE_WIDTH;
}

static void load_into_line(char *line, uint32_t size, uint32_t *len_out,
                           uint32_t *pos_out, const char *text)
{
    uint32_t len = 0;
    while (text[len] && len + 1 < size && len + 1 < HISTORY_LINE) {
        line[len] = text[len];
        len++;
    }
    line[len] = '\0';
    erase_input_from_prompt();
    cursor_x = prompt_start_x();
    if (len > 0)
        shell_print(line);
    *len_out = len;
    *pos_out = len;
}

static void history_add(const char *line)
{
    if (line[0] == '\0')
        return;
    if (history_count > 0 &&
        strcmp(history[history_count - 1], line) == 0)
        return; /* no consecutive duplicates */
    if (history_count >= HISTORY_MAX) {
        memmove(history[0], history[1],
                sizeof(history) - sizeof(history[0]));
        history_count--;
    }
    uint32_t len = 0;
    while (line[len] && len + 1 < HISTORY_LINE) {
        history[history_count][len] = line[len];
        len++;
    }
    history[history_count][len] = '\0';
    history_count++;
}

static void shell_read_line(char *line, uint32_t size)
{
    uint32_t len = 0;
    uint32_t pos = 0;
    int browse = -1; /* -1: current line, else history index */
    char stash[HISTORY_LINE];
    stash[0] = '\0';
    line[0] = '\0';

    for (;;) {
        int key = keyboard_getkey();

        if (key == '\n' || key == '\r') {
            shell_putc('\n');
            history_add(line);
            return;
        }
        if (key == 12) { /* Ctrl+L: clear and redraw prompt+line */
            shell_clear();
            cursor_x = SHELL_MARGIN;
            shell_print_prompt();
            if (len > 0)
                shell_print(line);
            cursor_x = prompt_start_x() + pos * LINE_WIDTH;
            continue;
        }
        if (key == KEY_UP) {
            if (history_count == 0)
                continue;
            if (browse < 0) {
                memcpy(stash, line, len + 1);
                browse = (int)history_count - 1;
            } else if (browse > 0) {
                browse--;
            } else {
                continue;
            }
            load_into_line(line, size, &len, &pos, history[browse]);
            continue;
        }
        if (key == KEY_DOWN) {
            if (browse < 0)
                continue;
            if (browse + 1 < (int)history_count) {
                browse++;
                load_into_line(line, size, &len, &pos, history[browse]);
            } else {
                browse = -1;
                load_into_line(line, size, &len, &pos, stash);
            }
            continue;
        }
        if (key == KEY_LEFT) {
            if (pos > 0) {
                pos--;
                cursor_x -= LINE_WIDTH;
            }
            continue;
        }
        if (key == KEY_RIGHT) {
            if (pos < len) {
                pos++;
                cursor_x += LINE_WIDTH;
            }
            continue;
        }
        if (key == '\b' || key == 127) {
            if (pos > 0) {
                memmove(line + pos - 1, line + pos, len - pos);
                len--;
                line[len] = '\0';
                pos--;
                serial_putc('\b');
                cursor_x = prompt_start_x() + pos * LINE_WIDTH;
                redraw_tail(line, len, pos);
            }
            continue;
        }
        if (key == KEY_DELETE) {
            if (pos < len) {
                memmove(line + pos, line + pos + 1, len - pos - 1);
                len--;
                line[len] = '\0';
                cursor_x = prompt_start_x() + pos * LINE_WIDTH;
                redraw_tail(line, len, pos);
            }
            continue;
        }
        if (key < 32 || key >= 127)
            continue; /* tab and other controls are ignored here */
        if (len + 1 >= size)
            continue;

        int at_end = (pos == len);
        memmove(line + pos + 1, line + pos, len - pos);
        line[pos] = (char)key;
        len++;
        line[len] = '\0';
        if (at_end) {
            shell_putc((char)key);
        } else {
            serial_putc((char)key);
            cursor_x = prompt_start_x() + pos * LINE_WIDTH;
            redraw_tail(line, len, pos);
            cursor_x += LINE_WIDTH;
        }
        pos++;
    }
}

void shell_run(void)
{
    cursor_x = SHELL_MARGIN;
    cursor_y = 236; /* below the boot banner lines */
    cwd_node = ramfs_root();
    shell_set_cwd(cwd_node);

    shell_println("LunarPSD shell -- type 'help'");

    char line[128];
    for (;;) {
        shell_print_prompt();
        shell_read_line(line, sizeof(line));
        commands_execute(line);
    }
}
