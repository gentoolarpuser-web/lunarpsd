#pragma once
#include <stdint.h>
#include <stdbool.h>

/* LunarPSD theme palette. */
#define FB_DEEP_SPACE   0x07090Du /* background: Deep Space Void */
#define FB_REGOLITH     0xE2E8F0u /* primary text: Regolith Silver */
#define FB_CRATER       0x475569u /* borders/muted: Crater Slate */
#define FB_EARTHSHINE   0x38BDF8u /* accent/prompt: Earthshine Cyan */
#define FB_AMBER        0xF59E0Bu /* warning/panic: Telemetry Amber */

struct framebuffer_info {
    uint64_t addr;
    uint32_t pitch;   /* bytes per scanline */
    uint32_t width;
    uint32_t height;
    uint8_t bpp;
};

/* Find and record the Multiboot2 framebuffer tag. False if absent
 * or not a 24/32 bpp RGB linear framebuffer. */
bool framebuffer_init(uint64_t mb2_info_ptr);
const struct framebuffer_info *framebuffer_get(void);

void fb_putpixel(uint32_t x, uint32_t y, uint32_t color);
void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void fb_clear(uint32_t color);

/* Scroll the region [top_y, height) up by `pixels` rows, clearing
 * the exposed bottom strip to black (used by the M3 shell). */
void fb_scroll_up(uint32_t top_y, uint32_t pixels);

/* Draw text with pixel scale (>=1). Returns the x after the text. */
uint32_t fb_draw_string(uint32_t x, uint32_t y, const char *s,
                        uint32_t fg, uint32_t bg, uint32_t scale);
uint32_t fb_draw_uint_dec(uint32_t x, uint32_t y, uint64_t value,
                          uint32_t fg, uint32_t bg, uint32_t scale);
uint32_t fb_draw_uint_hex(uint32_t x, uint32_t y, uint64_t value,
                          uint32_t fg, uint32_t bg, uint32_t scale);
