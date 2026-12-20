#include "pic.h"
#include "io.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define ICW1_INIT 0x11
#define ICW4_8086 0x01
#define PIC_EOI   0x20

void pic_init(void)
{
    uint8_t master_mask = inb(PIC1_DATA);
    uint8_t slave_mask = inb(PIC2_DATA);
    (void)master_mask;
    (void)slave_mask;

    outb(PIC1_CMD, ICW1_INIT);
    io_wait();
    outb(PIC2_CMD, ICW1_INIT);
    io_wait();
    outb(PIC1_DATA, 32);   /* master vectors 32-39 */
    io_wait();
    outb(PIC2_DATA, 40);   /* slave vectors 40-47 */
    io_wait();
    outb(PIC1_DATA, 4);    /* slave cascades on master IRQ2 */
    io_wait();
    outb(PIC2_DATA, 2);    /* slave cascade identity */
    io_wait();
    outb(PIC1_DATA, ICW4_8086);
    io_wait();
    outb(PIC2_DATA, ICW4_8086);
    io_wait();

    outb(PIC1_DATA, 0xFE); /* unmask IRQ0 only */
    outb(PIC2_DATA, 0xFF); /* slave fully masked */
}

void pic_send_eoi(uint8_t irq_line)
{
    if (irq_line >= 8)
        outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

void pic_set_mask(uint8_t irq_line, int masked)
{
    uint16_t data_port = (irq_line < 8) ? PIC1_DATA : PIC2_DATA;
    uint8_t bit = (uint8_t)(1u << (irq_line & 7));
    uint8_t value = inb(data_port);
    value = masked ? (uint8_t)(value | bit) : (uint8_t)(value & ~bit);
    outb(data_port, value);
}
