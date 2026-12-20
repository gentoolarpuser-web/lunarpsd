#include "canvas.h"
#include "../drivers/framebuffer.h"
#include "../drivers/font.h"
#include "../mm/heap.h"
#include "../kernel/string.h"

int canvas_init(struct canvas *c)
{
    const struct framebuffer_info *fb = framebuffer_get();
    if (fb->width == 0)
        return -1;
    c->width = fb->width;
    c->height = fb->height;
    c->pixels = kmalloc((size_t)c->width * c->height * sizeof(uint32_t));
    if (!c->pixels)
        return -1;
    canvas_clear(c, FB_DEEP_SPACE);
    return 0;
}

void canvas_free(struct canvas *c)
{
    kfree(c->pixels);
    c->pixels = 0;
    c->width = c->height = 0;
}

void canvas_clear(struct canvas *c, uint32_t color)
{
    canvas_fill(c, 0, 0, (int)c->width, (int)c->height, color);
}

void canvas_pixel(struct canvas *c, int x, int y, uint32_t color)
{
    if (x < 0 || y < 0 || (uint32_t)x >= c->width || (uint32_t)y >= c->height)
        return;
    c->pixels[(uint32_t)y * c->width + (uint32_t)x] = color;
}

void canvas_fill(struct canvas *c, int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if ((uint32_t)x >= c->width || (uint32_t)y >= c->height)
        return;
    if ((uint32_t)(x + w) > c->width) w = (int)c->width - x;
    if ((uint32_t)(y + h) > c->height) h = (int)c->height - y;
    for (int row = 0; row < h; row++) {
        uint32_t *dst = c->pixels + (uint32_t)(y + row) * c->width + (uint32_t)x;
        for (int col = 0; col < w; col++)
            dst[col] = color;
    }
}

void canvas_rect(struct canvas *c, int x, int y, int w, int h, uint32_t color)
{
    canvas_fill(c, x, y, w, 1, color);
    canvas_fill(c, x, y + h - 1, w, 1, color);
    canvas_fill(c, x, y, 1, h, color);
    canvas_fill(c, x + w - 1, y, 1, h, color);
}

static void draw_glyph(struct canvas *c, int x, int y, char ch,
                       uint32_t fg, uint32_t bg, int scale)
{
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126)
        uc = '?';
    const uint8_t *glyph = font8x16[uc - 32];
    for (int row = 0; row < FONT_H; row++) {
        for (int col = 0; col < FONT_W; col++) {
            int lit = (glyph[row] & (0x80u >> col)) != 0;
            if (!lit && bg == 0xFFFFFFFFu)
                continue; /* transparent background */
            canvas_fill(c, x + col * scale, y + row * scale, scale, scale,
                        lit ? fg : bg);
        }
    }
}

void canvas_text(struct canvas *c, int x, int y, const char *s,
                 uint32_t fg, uint32_t bg, int scale)
{
    int cx = x;
    for (; *s; s++) {
        draw_glyph(c, cx, y, *s, fg, bg, scale);
        cx += FONT_W * scale;
    }
}

int canvas_text_width(const char *s, int scale)
{
    int n = 0;
    while (s[n])
        n++;
    return n * FONT_W * scale;
}

void canvas_present(struct canvas *c)
{
    const struct framebuffer_info *fb = framebuffer_get();
    uint8_t *base = (uint8_t *)(uintptr_t)fb->addr;
    uint32_t bpp_bytes = fb->bpp / 8;
    uint32_t rows = c->height < fb->height ? c->height : fb->height;
    uint32_t cols = c->width < fb->width ? c->width : fb->width;

    for (uint32_t y = 0; y < rows; y++) {
        const uint32_t *src = c->pixels + (uint64_t)y * c->width;
        uint8_t *dst = base + (uint64_t)y * fb->pitch;
        if (bpp_bytes == 4) {
            memcpy(dst, src, (size_t)cols * 4);
        } else {
            for (uint32_t x = 0; x < cols; x++) {
                uint32_t color = src[x];
                dst[x * 3 + 0] = (uint8_t)(color & 0xFF);
                dst[x * 3 + 1] = (uint8_t)((color >> 8) & 0xFF);
                dst[x * 3 + 2] = (uint8_t)((color >> 16) & 0xFF);
            }
        }
    }
}
