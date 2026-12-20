#include "life.h"
#include "shell.h"
#include "../drivers/framebuffer.h"
#include "../drivers/keyboard.h"
#include "../cpu/pit.h"
#include "../mm/heap.h"

#define CELL 8u
#define HEADER_H 20u
#define STEP_TICKS 8u /* 80 ms per generation at 100 Hz */

static uint8_t *grid;
static uint8_t *scratch;
static uint32_t cols;
static uint32_t rows;
static uint32_t rng_state;
static uint32_t generation;

static uint32_t rnd(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static uint8_t *cell_at(uint8_t *buf, uint32_t x, uint32_t y)
{
    return &buf[y * cols + x];
}

static void randomize(void)
{
    for (uint32_t y = 0; y < rows; y++)
        for (uint32_t x = 0; x < cols; x++)
            *cell_at(grid, x, y) = (rnd() % 100u) < 28u;
    generation = 0;
}

static uint32_t neighbours(uint32_t x, uint32_t y)
{
    uint32_t n = 0;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0)
                continue;
            uint32_t nx = (uint32_t)(((int)x + dx + (int)cols) % (int)cols);
            uint32_t ny = (uint32_t)(((int)y + dy + (int)rows) % (int)rows);
            n += *cell_at(grid, nx, ny);
        }
    }
    return n;
}

static void step(void)
{
    for (uint32_t y = 0; y < rows; y++) {
        for (uint32_t x = 0; x < cols; x++) {
            uint32_t n = neighbours(x, y);
            uint8_t alive = *cell_at(grid, x, y);
            *cell_at(scratch, x, y) = (uint8_t)(alive ? (n == 2 || n == 3)
                                                     : (n == 3));
        }
    }
    uint8_t *tmp = grid;
    grid = scratch;
    scratch = tmp;
    generation++;
}

static void draw(int paused)
{
    const struct framebuffer_info *fb = framebuffer_get();
    fb_fill_rect(0, HEADER_H, fb->width, fb->height - HEADER_H, FB_DEEP_SPACE);
    for (uint32_t y = 0; y < rows; y++)
        for (uint32_t x = 0; x < cols; x++)
            if (*cell_at(grid, x, y))
                fb_fill_rect(x * CELL + 1, HEADER_H + y * CELL + 1,
                             CELL - 2, CELL - 2, FB_EARTHSHINE);

    fb_fill_rect(0, 0, fb->width, HEADER_H, FB_DEEP_SPACE);
    uint32_t tx = fb_draw_string(8, 2, "life ", FB_EARTHSHINE, FB_DEEP_SPACE, 1);
    tx = fb_draw_string(tx, 2, paused ? "[paused] " : "[running] ",
                        FB_REGOLITH, FB_DEEP_SPACE, 1);
    tx = fb_draw_string(tx, 2, "gen ", FB_CRATER, FB_DEEP_SPACE, 1);
    tx = fb_draw_uint_dec(tx, 2, generation, FB_CRATER, FB_DEEP_SPACE, 1);
    fb_draw_string(tx, 2, "  space:pause/step  r:random  q:quit",
                   FB_CRATER, FB_DEEP_SPACE, 1);
}

void life_run(void)
{
    const struct framebuffer_info *fb = framebuffer_get();
    cols = fb->width / CELL;
    rows = (fb->height - HEADER_H) / CELL;
    if (cols < 8 || rows < 8) {
        shell_println("life: framebuffer too small");
        return;
    }

    grid = kmalloc((size_t)cols * rows);
    scratch = kmalloc((size_t)cols * rows);
    if (!grid || !scratch) {
        kfree(grid);
        kfree(scratch);
        grid = scratch = 0;
        shell_println("life: out of memory");
        return;
    }

    rng_state = (uint32_t)pit_ticks() * 2654435761u + 0x9E3779B9u;
    randomize();
    draw(0);

    int paused = 0;
    uint64_t last_step = pit_ticks();
    for (;;) {
        int key;
        while (keyboard_trygetkey(&key)) {
            if (key == 'q')
                goto done;
            if (key == 'r') {
                randomize();
                paused = 0;
                draw(0);
            } else if (key == ' ') {
                if (paused) {
                    step();
                } else {
                    paused = 1;
                }
                draw(paused);
            }
        }

        if (!paused && pit_ticks() - last_step >= STEP_TICKS) {
            last_step = pit_ticks();
            step();
            draw(0);
        }
        __asm__ volatile ("hlt");
    }

done:
    kfree(grid);
    kfree(scratch);
    grid = scratch = 0;
    shell_clear();
}
