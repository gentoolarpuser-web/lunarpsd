#pragma once
#include <stdint.h>

/* Off-screen 32-bit back buffer the size of the framebuffer.
 * All drawing goes here; canvas_present() blits it to the hardware
 * framebuffer once per frame, so there is no flicker. */

struct canvas {
    uint32_t *pixels;
    uint32_t width;
    uint32_t height;
};

int canvas_init(struct canvas *c);
void canvas_free(struct canvas *c);

void canvas_clear(struct canvas *c, uint32_t color);
void canvas_pixel(struct canvas *c, int x, int y, uint32_t color);
void canvas_fill(struct canvas *c, int x, int y, int w, int h, uint32_t color);
void canvas_rect(struct canvas *c, int x, int y, int w, int h, uint32_t color);
void canvas_text(struct canvas *c, int x, int y, const char *s,
                 uint32_t fg, uint32_t bg, int scale);
int canvas_text_width(const char *s, int scale);

/* Copy the buffer into the linear framebuffer (24 or 32 bpp). */
void canvas_present(struct canvas *c);
