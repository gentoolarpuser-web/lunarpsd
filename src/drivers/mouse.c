#include "mouse.h"
#include "framebuffer.h"
#include "keyboard.h"
#include "../cpu/io.h"
#include "../cpu/idt.h"
#include "../cpu/pic.h"
#include "../cpu/isr.h"

static int mouse_x;
static int mouse_y;
static int mouse_buttons;

static uint8_t packet[3];
static int packet_index;
static volatile int mouse_dirty;

static void mouse_wait(int for_input)
{
    for (int timeout = 100000; timeout > 0; timeout--) {
        uint8_t status = inb(0x64);
        if (for_input) {
            if (!(status & 0x02))
                return;
        } else if (status & 0x01) {
            return;
        }
    }
}

static void mouse_write(uint8_t value)
{
    mouse_wait(1);
    outb(0x64, 0xD4); /* next byte goes to the auxiliary device */
    mouse_wait(1);
    outb(0x60, value);
}

static uint8_t mouse_read(void)
{
    mouse_wait(0);
    return inb(0x60);
}

static void mouse_irq_handler(struct interrupt_frame *frame)
{
    (void)frame;
    ps2_irq_dispatch();
}

void mouse_handle_byte(uint8_t data)
{
    /* Byte 0 of a PS/2 packet always has bit 3 set. If we are at a
     * packet boundary and it is clear, a byte was dropped: skip it
     * so X/Y are never assembled from misaligned bytes. */
    if (packet_index == 0 && (data & 0x08) == 0)
        return;

    packet[packet_index++] = data;
    if (packet_index < 3)
        return;
    packet_index = 0;

    if (packet[0] & 0xC0)
        return; /* overflow bits: drop this packet */

    /* 9-bit sign extension: bit 4 (X) / bit 5 (Y) of byte 0 are the
     * sign bits, lifted to bit 8 of the delta. */
    int dx = (int)packet[1] - (int)((packet[0] << 4) & 0x100);
    int dy = (int)packet[2] - (int)((packet[0] << 3) & 0x100);

    mouse_x += dx;
    mouse_y -= dy;

    const struct framebuffer_info *fb = framebuffer_get();
    int max_x = (int)fb->width - 1;
    int max_y = (int)fb->height - 1;
    if (mouse_x < 0) mouse_x = 0;
    if (mouse_y < 0) mouse_y = 0;
    if (mouse_x > max_x) mouse_x = max_x;
    if (mouse_y > max_y) mouse_y = max_y;

    mouse_buttons = packet[0] & 0x07;
    mouse_dirty = 1;
}

int mouse_consume_dirty(void)
{
    int dirty = mouse_dirty;
    mouse_dirty = 0;
    return dirty;
}

void mouse_init(void)
{
    /* Enable the auxiliary (mouse) port. */
    mouse_wait(1);
    outb(0x64, 0xA8);

    /* Controller config: aux interrupt on, aux clock enabled. */
    mouse_wait(1);
    outb(0x64, 0x20);
    mouse_wait(0);
    uint8_t config = inb(0x60);
    config |= 0x02;
    config &= (uint8_t)~0x20;
    mouse_wait(1);
    outb(0x64, 0x60);
    mouse_wait(1);
    outb(0x60, config);

    mouse_write(0xF6); /* set defaults */
    (void)mouse_read();
    mouse_write(0xF4); /* enable data reporting */
    (void)mouse_read();

    irq_register_handler(12, mouse_irq_handler);
    pic_set_mask(2, 0);  /* master cascade for the slave PIC */
    pic_set_mask(12, 0); /* mouse on the slave */

    const struct framebuffer_info *fb = framebuffer_get();
    mouse_x = (int)fb->width / 2;
    mouse_y = (int)fb->height / 2;
    packet_index = 0;
    mouse_buttons = 0;
}

void mouse_get_state(struct mouse_state *out)
{
    out->x = mouse_x;
    out->y = mouse_y;
    out->left = mouse_buttons & 1;
    out->right = (mouse_buttons >> 1) & 1;
}
