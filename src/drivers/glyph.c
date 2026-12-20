#include "glyph.h"
#include "framebuffer.h"

static uint32_t lit_count;

static void fill_rounded_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                              uint32_t color)
{
    const uint32_t r = 6; /* corner radius */
    for (uint32_t yy = 0; yy < h; yy++) {
        for (uint32_t xx = 0; xx < w; xx++) {
            int in_corner_x = (xx < r) ? (int)(r - xx) : (xx >= w - r) ? (int)(xx - (w - r - 1)) : 0;
            int in_corner_y = (yy < r) ? (int)(r - yy) : (yy >= h - r) ? (int)(yy - (h - r - 1)) : 0;
            if (in_corner_x > 0 && in_corner_y > 0 &&
                in_corner_x * in_corner_x + in_corner_y * in_corner_y > (int)(r * r))
                continue;
            fb_putpixel(x + xx, y + yy, color);
        }
    }
}

void glyph_draw(void)
{
    const struct framebuffer_info *fb = framebuffer_get();
    if (fb->width == 0)
        return;

    const uint32_t margin = 16;
    const uint32_t gap = 10;
    const uint32_t y = 12;
    const uint32_t h = 28;
    uint32_t avail = fb->width - 2 * margin;
    uint32_t seg_w = (avail - 5 * gap) / 6;
    if (seg_w == 0)
        return;

    for (uint32_t i = 0; i < 6; i++) {
        uint32_t x = margin + i * (seg_w + gap);
        uint32_t color = (i < lit_count) ? FB_EARTHSHINE : FB_CRATER;
        fill_rounded_rect(x, y, seg_w, h, color);
    }
    /* thin crater-slate rule under the bar */
    fb_fill_rect(margin, y + h + 8, avail, 2, FB_CRATER);
}

void glyph_init(void)
{
    lit_count = 0;
    glyph_draw();
}

void glyph_set_count(uint32_t lit)
{
    lit_count = (lit > 6) ? 6 : lit;
    glyph_draw();
}

uint32_t glyph_count(void)
{
    return lit_count;
}
