#include "framebuffer.h"
#include "font.h"
#include "../boot/multiboot2.h"
#include "../kernel/string.h"
#include <stddef.h>

static struct framebuffer_info fb;
static volatile uint8_t *fb_base;

bool framebuffer_init(uint64_t mb2_info_ptr)
{
    const struct mb2_info_header *info =
        (const struct mb2_info_header *)(uintptr_t)mb2_info_ptr;
    uint8_t *p = (uint8_t *)info + sizeof(*info);
    uint8_t *end = (uint8_t *)info + info->total_size;

    while (p + sizeof(struct mb2_tag) <= end) {
        const struct mb2_tag *tag = (const struct mb2_tag *)p;
        if (tag->type == MB2_TAG_END)
            break;
        if (tag->type == MB2_TAG_FRAMEBUFFER) {
            const struct mb2_tag_framebuffer *f =
                (const struct mb2_tag_framebuffer *)p;
            if (f->framebuffer_type != 1 ||
                (f->framebuffer_bpp != 24 && f->framebuffer_bpp != 32))
                return false;
            fb.addr = f->framebuffer_addr;
            fb.pitch = f->framebuffer_pitch;
            fb.width = f->framebuffer_width;
            fb.height = f->framebuffer_height;
            fb.bpp = f->framebuffer_bpp;
            fb_base = (volatile uint8_t *)(uintptr_t)fb.addr;
            return fb.width > 0 && fb.height > 0 &&
                   fb.pitch >= fb.width * (fb.bpp / 8);
        }
        p += (tag->size + 7u) & ~7u;
    }
    return false;
}

const struct framebuffer_info *framebuffer_get(void)
{
    return &fb;
}

void fb_putpixel(uint32_t x, uint32_t y, uint32_t color)
{
    if (!fb_base || x >= fb.width || y >= fb.height)
        return;
    /* Colour values are 0xRRGGBB; memory order is B,G,R(,unused). */
    uint32_t bytespp = fb.bpp / 8;
    volatile uint8_t *p = fb_base + (size_t)y * fb.pitch + (size_t)x * bytespp;
    p[0] = (uint8_t)(color & 0xFF);
    p[1] = (uint8_t)((color >> 8) & 0xFF);
    p[2] = (uint8_t)((color >> 16) & 0xFF);
    if (bytespp == 4)
        p[3] = 0;
}

void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    for (uint32_t yy = y; yy < y + h; yy++)
        for (uint32_t xx = x; xx < x + w; xx++)
            fb_putpixel(xx, yy, color);
}

void fb_clear(uint32_t color)
{
    fb_fill_rect(0, 0, fb.width, fb.height, color);
}

void fb_scroll_up(uint32_t top_y, uint32_t pixels)
{
    if (!fb_base || pixels == 0 || top_y >= fb.height || pixels >= fb.height - top_y)
        return;
    size_t region_offset = (size_t)top_y * fb.pitch;
    size_t region_bytes = (size_t)(fb.height - top_y) * fb.pitch;
    size_t shift_bytes = (size_t)pixels * fb.pitch;
    uint8_t *base = (uint8_t *)(uintptr_t)fb_base;
    memmove(base + region_offset, base + region_offset + shift_bytes,
            region_bytes - shift_bytes);
    /* All-zero bytes are black in both 24 and 32 bpp layouts. */
    memset(base + region_offset + region_bytes - shift_bytes, 0, shift_bytes);
}

static void draw_char(uint32_t x, uint32_t y, char c,
                      uint32_t fg, uint32_t bg, uint32_t scale)
{
    unsigned char uc = (unsigned char)c;
    if (uc < 32 || uc > 126)
        uc = '?';
    const uint8_t *glyph = font8x16[uc - 32];

    for (uint32_t row = 0; row < FONT_H; row++) {
        for (uint32_t col = 0; col < FONT_W; col++) {
            uint32_t color = (glyph[row] & (0x80u >> col)) ? fg : bg;
            fb_fill_rect(x + col * scale, y + row * scale, scale, scale, color);
        }
    }
}

uint32_t fb_draw_string(uint32_t x, uint32_t y, const char *s,
                        uint32_t fg, uint32_t bg, uint32_t scale)
{
    uint32_t cx = x;
    for (; *s; s++) {
        draw_char(cx, y, *s, fg, bg, scale);
        cx += FONT_W * scale;
    }
    return cx;
}

uint32_t fb_draw_uint_dec(uint32_t x, uint32_t y, uint64_t value,
                          uint32_t fg, uint32_t bg, uint32_t scale)
{
    char buf[24];
    int i = 0;
    if (value == 0)
        buf[i++] = '0';
    while (value) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    uint32_t cx = x;
    while (i > 0) {
        draw_char(cx, y, buf[--i], fg, bg, scale);
        cx += FONT_W * scale;
    }
    return cx;
}

uint32_t fb_draw_uint_hex(uint32_t x, uint32_t y, uint64_t value,
                          uint32_t fg, uint32_t bg, uint32_t scale)
{
    static const char digits[] = "0123456789abcdef";
    uint32_t cx = fb_draw_string(x, y, "0x", fg, bg, scale);
    for (int shift = 60; shift >= 0; shift -= 4) {
        draw_char(cx, y, digits[(value >> shift) & 0xF], fg, bg, scale);
        cx += FONT_W * scale;
    }
    return cx;
}
