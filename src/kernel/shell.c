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

static void shell_putc(char c)
{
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
    fb_draw_string(cursor_x, cursor_y, s, FB_OFFWHITE, FB_BLACK, 1);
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
    shell_print("vezer:");
    shell_print(cwd_path);
    shell_print("> ");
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
    fb_clear(FB_BLACK);
    glyph_draw(); /* preserves the lit-segment count */
    cursor_x = SHELL_MARGIN;
    cursor_y = SCROLL_TOP;
}

static void shell_backspace_visual(void)
{
    if (cursor_x <= SHELL_MARGIN)
        return;
    cursor_x -= LINE_WIDTH;
    fb_fill_rect(cursor_x, cursor_y, LINE_WIDTH, LINE_H, FB_BLACK);
    serial_putc('\b');
}

static void shell_read_line(char *line, uint32_t size)
{
    uint32_t len = 0;
    line[0] = '\0';

    for (;;) {
        char c = keyboard_getchar();
        if (c == '\n' || c == '\r') {
            shell_putc('\n');
            return;
        }
        if (c == '\b' || c == 127) {
            if (len > 0) {
                len--;
                line[len] = '\0';
                shell_backspace_visual();
            }
            continue;
        }
        if (c == '\t')
            continue;
        if (c >= 32 && c < 127 && len + 1 < size) {
            line[len++] = c;
            line[len] = '\0';
            shell_putc(c);
        }
    }
}

void shell_run(void)
{
    cursor_x = SHELL_MARGIN;
    cursor_y = 236; /* below the boot banner lines */
    cwd_node = ramfs_root();
    shell_set_cwd(cwd_node);

    shell_println("Vezer shell -- type 'help'");

    char line[128];
    for (;;) {
        shell_print_prompt();
        shell_read_line(line, sizeof(line));
        commands_execute(line);
    }
}
