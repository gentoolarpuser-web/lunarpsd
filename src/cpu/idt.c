#include "idt.h"
#include "gdt.h"
#include "pic.h"
#include "../kernel/panic.h"
#include "../kernel/shell.h"
#include "../kernel/string.h"
#include "syscall.h"
#include "../drivers/serial.h"
#include <stddef.h>

struct idt_entry {
    uint16_t isr_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attr;
    uint16_t isr_mid;
    uint32_t isr_high;
    uint32_t reserved;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

extern uint64_t isr_stub_table[48];

static struct idt_entry idt[256];
static irq_handler_fn irq_handlers[16];

void irq_register_handler(uint8_t irq_line, irq_handler_fn handler)
{
    if (irq_line >= 16)
        return;
    irq_handlers[irq_line] = handler;
}

void irq_dispatcher(struct interrupt_frame *frame)
{
    uint8_t irq_line = (uint8_t)(frame->vector - 32);
    if (irq_line < 16 && irq_handlers[irq_line])
        irq_handlers[irq_line](frame);
    pic_send_eoi(irq_line);
}

void exception_handler(struct interrupt_frame *frame)
{
    /* A fault in Ring 3 kills only the process; the kernel itself
     * must never panic because of a user program. */
    if ((frame->cs & 3) == 3) {
        __asm__ volatile ("cli");
        uint64_t cr2;
        __asm__ volatile ("movq %%cr2, %0" : "=r"(cr2));
        shell_print("process killed: exception ");
        shell_print_dec(frame->vector);
        shell_print(" rip ");
        shell_print_hex(frame->rip);
        shell_print(" err ");
        shell_print_hex(frame->error_code);
        shell_print(" cr2 ");
        shell_print_hex(cr2);
        shell_println("");
        user_exit(139);
    }
    {
    }
    panic_exception(frame);
}

void idt_init(void)
{
    memset(idt, 0, sizeof(idt));
    memset(irq_handlers, 0, sizeof(irq_handlers));

    for (uint32_t vector = 0; vector < 48; vector++) {
        uint64_t handler = isr_stub_table[vector];
        uint8_t ist = (vector == 8) ? 1 : 0; /* #DF via TSS IST1 */
        idt[vector].isr_low = (uint16_t)(handler & 0xFFFFu);
        idt[vector].selector = GDT_KERNEL_CODE;
        idt[vector].ist = ist;
        idt[vector].type_attr = 0x8E; /* present, ring0, interrupt gate */
        idt[vector].isr_mid = (uint16_t)((handler >> 16) & 0xFFFFu);
        idt[vector].isr_high = (uint32_t)(handler >> 32);
        idt[vector].reserved = 0;
    }

    struct idt_ptr ptr;
    ptr.limit = (uint16_t)(sizeof(idt) - 1);
    ptr.base = (uint64_t)(uintptr_t)idt;
    __asm__ volatile ("lidt %0" : : "m"(ptr) : "memory");
}
