#pragma once
#include <stdint.h>

/* Layout must match the push order in isr.asm's interrupt_common:
 * registers are pushed rax..r15, so memory from RSP upward is
 * r15..rax, then vector, error_code, then the CPU-pushed
 * rip/cs/rflags. (rsp/ss the CPU pushes on a ring change are not
 * part of this frame; Vezer is Ring-0 only in 0.1.0, and the
 * panic handler never returns.) */
struct interrupt_frame {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t r11;
    uint64_t r10;
    uint64_t r9;
    uint64_t r8;
    uint64_t rdi;
    uint64_t rsi;
    uint64_t rbp;
    uint64_t rbx;
    uint64_t rdx;
    uint64_t rcx;
    uint64_t rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
};

typedef void (*irq_handler_fn)(struct interrupt_frame *frame);
