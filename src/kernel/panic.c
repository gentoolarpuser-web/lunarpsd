#include "panic.h"
#include "string.h"
#include "../drivers/serial.h"
#include "../drivers/framebuffer.h"

static const char *exception_names[32] = {
    "#DE Divide Error", "#DB Debug", "#NMI NMI", "#BP Breakpoint",
    "#OF Overflow", "#BR Bound Range", "#UD Invalid Opcode", "#NM No Math",
    "#DF Double Fault", "#CS Coprocessor Segment", "#TS Invalid TSS",
    "#NP Segment Not Present", "#SS Stack Fault", "#GP General Protection",
    "#PF Page Fault", "(reserved 15)", "#MF x87 FPU", "#AC Alignment Check",
    "#MC Machine Check", "#XM SIMD FPU", "#VE Virtualization",
    "#CP Control Protection", "(reserved 22)", "(reserved 23)",
    "(reserved 24)", "(reserved 25)", "(reserved 26)", "(reserved 27)",
    "#HV Hypervisor", "#VC VMM Communication", "#SX Security",
    "(reserved 31)",
};

static void halt_forever(void) __attribute__((noreturn));

static void halt_forever(void)
{
    for (;;)
        __asm__ volatile ("cli; hlt");
}

static void serial_reg(const char *name, uint64_t value)
{
    serial_puts("  ");
    serial_puts(name);
    serial_puts(" = ");
    serial_print_hex64(value);
    serial_putc('\n');
}

static uint32_t draw_label_value(uint32_t x, uint32_t y, const char *label,
                                 uint64_t value, uint32_t scale)
{
    x = fb_draw_string(x, y, label, FB_AMBER, FB_DEEP_SPACE, scale);
    x = fb_draw_string(x, y, " ", FB_AMBER, FB_DEEP_SPACE, scale);
    return fb_draw_uint_hex(x, y, value, FB_REGOLITH, FB_DEEP_SPACE, scale);
}

static void render_panic_screen(struct interrupt_frame *frame,
                                const char *message)
{
    const struct framebuffer_info *fb = framebuffer_get();
    if (fb->width == 0)
        return;

    fb_clear(FB_DEEP_SPACE);

    /* Red title bar: black VEZER PANIC on Nothing Red. */
    fb_fill_rect(0, 0, fb->width, 44, FB_AMBER);
    fb_draw_string(16, 8, "VEZER PANIC", FB_DEEP_SPACE, FB_AMBER, 2);

    uint32_t y = 60;
    if (message) {
        fb_draw_string(16, y, message, FB_REGOLITH, FB_DEEP_SPACE, 1);
        y += 24;
    }
    if (frame->vector < 32) {
        uint32_t x = fb_draw_string(16, y, "EXCEPTION ", FB_AMBER, FB_DEEP_SPACE, 1);
        x = fb_draw_uint_dec(x, y, frame->vector, FB_REGOLITH, FB_DEEP_SPACE, 1);
        x = fb_draw_string(x, y, "  ", FB_REGOLITH, FB_DEEP_SPACE, 1);
        fb_draw_string(x, y, exception_names[frame->vector],
                       FB_REGOLITH, FB_DEEP_SPACE, 1);
        y += 20;
    }

    uint32_t x = draw_label_value(16, y, "RIP", frame->rip, 1);
    x = draw_label_value(x + 16, y, "CS", frame->cs, 1);
    x = draw_label_value(x + 16, y, "RFLAGS", frame->rflags, 1);
    y += 20;
    x = draw_label_value(16, y, "VECTOR", frame->vector, 1);
    draw_label_value(x + 16, y, "ERROR", frame->error_code, 1);
    y += 32;

    static const char *reg_names[15] = {
        "RAX", "RBX", "RCX", "RDX", "RSI", "RDI", "RBP",
        "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15",
    };
    uint64_t values[15] = {
        frame->rax, frame->rbx, frame->rcx, frame->rdx, frame->rsi,
        frame->rdi, frame->rbp, frame->r8, frame->r9, frame->r10,
        frame->r11, frame->r12, frame->r13, frame->r14, frame->r15,
    };
    uint32_t col_x[3] = {16, 280, 544};
    for (uint32_t i = 0; i < 15; i++) {
        uint32_t rx = col_x[i % 3];
        uint32_t ry = y + (i / 3) * 20;
        draw_label_value(rx, ry, reg_names[i], values[i], 1);
    }

    fb_draw_string(16, y + 5 * 20 + 16, "SYSTEM HALTED",
                   FB_AMBER, FB_DEEP_SPACE, 1);
}

static void panic_common(struct interrupt_frame *frame,const char *message)
    __attribute__((noreturn));

static void panic_common(struct interrupt_frame *frame, const char *message)
{
    __asm__ volatile ("cli");

    /* The fault may have happened while a user address space was
     * active; the panic screen needs the kernel page tables. */
    extern uint64_t kernel_cr3;
    if (kernel_cr3) {
        uint64_t cr3 = kernel_cr3;
        __asm__ volatile ("movq %0, %%cr3" : : "r"(cr3) : "memory");
    }

    serial_puts("\n*** VEZER PANIC ***\n");
    if (message) {
        serial_puts(message);
        serial_putc('\n');
    }
    if (frame->vector < 32) {
        serial_printf("exception %u: %s\n", (unsigned int)frame->vector,
                      exception_names[frame->vector]);
    }
    serial_reg("RIP", frame->rip);
    serial_reg("CS", frame->cs);
    serial_reg("RFLAGS", frame->rflags);
    serial_reg("VECTOR", frame->vector);
    serial_reg("ERROR", frame->error_code);
    serial_reg("RAX", frame->rax);
    serial_reg("RBX", frame->rbx);
    serial_reg("RCX", frame->rcx);
    serial_reg("RDX", frame->rdx);
    serial_reg("RSI", frame->rsi);
    serial_reg("RDI", frame->rdi);
    serial_reg("RBP", frame->rbp);
    serial_reg("R8", frame->r8);
    serial_reg("R9", frame->r9);
    serial_reg("R10", frame->r10);
    serial_reg("R11", frame->r11);
    serial_reg("R12", frame->r12);
    serial_reg("R13", frame->r13);
    serial_reg("R14", frame->r14);
    serial_reg("R15", frame->r15);

    render_panic_screen(frame, message);
    halt_forever();
}

void panic_exception(struct interrupt_frame *frame)
{
    panic_common(frame, 0);
}

void panic(const char *message)
{
    struct interrupt_frame frame;
    memset(&frame, 0, sizeof(frame));
    frame.vector = 255; /* not a CPU exception; regs are zero */
    panic_common(&frame, message);
}
