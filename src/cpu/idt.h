#pragma once
#include <stdint.h>
#include "isr.h"

/* Install IDT gates for vectors 0-47 from isr.asm's stub table.
 * Vectors >= 48 are left not-present. Interrupts are NOT enabled
 * here; call sti only after PIC/PIT are ready. */
void idt_init(void);

/* Register a handler for a hardware IRQ line (0-15). M3's keyboard
 * driver will use this for IRQ1. Passing NULL unregisters. */
void irq_register_handler(uint8_t irq_line, irq_handler_fn handler);

/* Called from isr.asm for vectors >= 32. Sends EOI after the
 * registered handler (if any) has run. */
void irq_dispatcher(struct interrupt_frame *frame);

/* Called from isr.asm for vectors < 32. Never returns. */
void exception_handler(struct interrupt_frame *frame);
