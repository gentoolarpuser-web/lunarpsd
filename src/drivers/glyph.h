#pragma once
#include <stdint.h>

/* 6-segment Glyph status bar pinned to the top of the screen. */
void glyph_init(void);
void glyph_set_count(uint32_t lit); /* 0..6: light the first N segments */
uint32_t glyph_count(void);
void glyph_draw(void);
