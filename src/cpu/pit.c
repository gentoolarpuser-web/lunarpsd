#include "pit.h"
#include "io.h"
#include "idt.h"

#define PIT_BASE_HZ 1193182u
#define PIT_CMD  0x43
#define PIT_CH0  0x40

static volatile uint64_t ticks;

static void pit_irq_handler(struct interrupt_frame *frame)
{
    (void)frame;
    ticks++;
}

void pit_init(uint32_t frequency_hz)
{
    if (frequency_hz == 0)
        return;
    uint32_t divisor = PIT_BASE_HZ / frequency_hz;
    ticks = 0;
    irq_register_handler(0, pit_irq_handler);
    outb(PIT_CMD, 0x36); /* channel 0, lobyte/hibyte, mode 3 */
    outb(PIT_CH0, (uint8_t)(divisor & 0xFFu));
    outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFFu));
}

uint64_t pit_ticks(void)
{
    return ticks;
}
