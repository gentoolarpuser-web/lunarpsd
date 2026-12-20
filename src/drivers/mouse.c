#include "mouse.h"
#include "framebuffer.h"
#include "keyboard.h"
#include "serial.h"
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
static int mouse_sensitivity = 1;

void mouse_set_sensitivity(int factor)
{
    mouse_sensitivity = factor >= 1 ? factor : 1;
}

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
    /* ps2_irq_dispatch() reads the 8042 status first: it returns
     * unless data is ready (bit 0) and routes the byte to the mouse
     * only when it is auxiliary data (bit 5), so keyboard bytes are
     * never decoded as mouse bytes (and vice versa). */
    ps2_irq_dispatch();
}

void mouse_handle_byte(uint8_t data)
{
    /* Byte 0 of a PS/2 packet always has bit 3 set and the overflow
     * bits (6, 7) clear. At a packet boundary anything else is a
     * stray/desynced byte (dropped byte, ACK, ...): discard it and
     * stay at the boundary so X/Y are never assembled misaligned. */
    if (packet_index == 0 && (((data & 0x08) == 0) || ((data & 0xC0) != 0)))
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

    /* Wayland/QEMU deliver tiny 1-3 px deltas; the WM configures a
     * sensitivity factor so the pointer crosses the screen. */
    dx *= mouse_sensitivity;
    dy *= mouse_sensitivity;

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

    /* Log the first few decoded packets (movement AND button-only
     * ones) so the stream can be verified. */
    static int logged;
    if (logged < 8) {
        serial_printf("mouse: pkt btn=%x dx=%d dy=%d\n", mouse_buttons, dx, dy);
        logged++;
    }
}

int mouse_consume_dirty(void)
{
    int dirty = mouse_dirty;
    mouse_dirty = 0;
    return dirty;
}

void mouse_init(void)
{
    /* Controller setup happens once (at boot, before any user
     * typing). Re-running it on every `dream` launch could read a
     * key byte as the 8042 config byte and disable the keyboard. */
    static int controller_ready;
    if (controller_ready) {
        packet_index = 0;
        mouse_buttons = 0;
        return;
    }
    controller_ready = 1;

    /* Enable the auxiliary (mouse) port. */
    mouse_wait(1);
    outb(0x64, 0xA8);

    /* Controller config: aux interrupt on, aux clock enabled.
     * Drain first: a leftover key byte would otherwise be read as
     * the config and written back, possibly disabling the keyboard. */
    while (inb(0x64) & 0x01)
        (void)inb(0x60);
    mouse_wait(1);
    outb(0x64, 0x20);
    mouse_wait(0);
    uint8_t config = inb(0x60);
    if (config & 0x80) {
        /* Not a config byte (a scancode slipped in): keep the known
         * defaults instead of writing garbage. */
        serial_printf("mouse: unexpected config byte %x, using default\n", config);
        config = 0x47; /* int on, translation on, clocks enabled */
    }
    config |= 0x02;
    config &= (uint8_t)~0x20;
    mouse_wait(1);
    outb(0x64, 0x60);
    mouse_wait(1);
    outb(0x60, config);

    mouse_write(0xF6); /* set defaults */
    (void)mouse_read(); /* ACK 0xFA */
    mouse_write(0xF4); /* enable data reporting */
    (void)mouse_read(); /* ACK 0xFA */

    /* The ACK may have left extra bytes queued; flush them so the
     * first IRQ 12 byte is byte 0 of a real packet. */
    while (inb(0x64) & 0x01)
        (void)inb(0x60);
    packet_index = 0;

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
