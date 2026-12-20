#include "gdt.h"
#include <stdint.h>
#include "../kernel/string.h"

/* Stack the CPU switches to on interrupts/syscalls from Ring 3.
 * Dedicated, so a user entry never runs into the shell's frames
 * on the boot stack. */
uint8_t user_entry_stack[16384] __attribute__((aligned(16)));
uint8_t *const user_entry_stack_top = user_entry_stack + sizeof(user_entry_stack);

struct tss64 {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iopb_offset;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static uint64_t gdt_entries[7];
static struct tss64 tss __attribute__((aligned(16)));
static uint8_t df_stack[16384] __attribute__((aligned(16)));

static uint64_t encode_segment(uint32_t limit, uint64_t base,
                               uint8_t access, uint8_t flags)
{
    uint64_t d = 0;
    d |= (uint64_t)(limit & 0xFFFFu);
    d |= (base & 0xFFFFu) << 16;
    d |= ((base >> 16) & 0xFFu) << 32;
    d |= (uint64_t)access << 40;
    d |= (uint64_t)((limit >> 16) & 0xFu) << 48;
    d |= (uint64_t)(flags & 0xFu) << 52;
    d |= ((base >> 24) & 0xFFu) << 56;
    return d;
}

void gdt_init(void)
{
    memset(&tss, 0, sizeof(tss));
    tss.rsp0 = (uint64_t)(uintptr_t)user_entry_stack_top;
    tss.ist[0] = (uint64_t)(uintptr_t)(df_stack + sizeof(df_stack)); /* IST1 */
    tss.iopb_offset = (uint16_t)sizeof(tss);

    gdt_entries[0] = 0;
    gdt_entries[1] = encode_segment(0xFFFFFu, 0, 0x9A, 0xA); /* kernel code 64 */
    gdt_entries[2] = encode_segment(0xFFFFFu, 0, 0x92, 0x0); /* kernel data */
    gdt_entries[3] = encode_segment(0xFFFFFu, 0, 0xF2, 0x0); /* user data */
    gdt_entries[4] = encode_segment(0xFFFFFu, 0, 0xFA, 0xA); /* user code 64 */

    uint64_t tss_base = (uint64_t)(uintptr_t)&tss;
    gdt_entries[5] = encode_segment(sizeof(tss) - 1, tss_base, 0x89, 0x0);
    gdt_entries[6] = tss_base >> 32;

    struct gdt_ptr ptr;
    ptr.limit = (uint16_t)(sizeof(gdt_entries) - 1);
    ptr.base = (uint64_t)(uintptr_t)gdt_entries;

    __asm__ volatile (
        "lgdt %0\n"
        "movw $0x10, %%ax\n"        /* kernel data selector */
        "movw %%ax, %%ds\n"
        "movw %%ax, %%es\n"
        "movw %%ax, %%ss\n"
        "movw %%ax, %%fs\n"
        "movw %%ax, %%gs\n"
        "movw $0x28, %%ax\n"        /* TSS selector */
        "ltr %%ax\n"
        : : "m"(ptr) : "memory", "ax");
}
