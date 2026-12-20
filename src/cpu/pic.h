#pragma once
#include <stdint.h>

/* 8259 PIC: remap master to vectors 32-39, slave to 40-47.
 * After init only IRQ0 (timer) is unmasked. */
void pic_init(void);
void pic_send_eoi(uint8_t irq_line);
void pic_set_mask(uint8_t irq_line, int masked);
