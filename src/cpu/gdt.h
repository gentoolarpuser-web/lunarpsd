#pragma once

/* Selectors in the GDT. Order matters for syscall/sysret:
 * SYSCALL loads CS = STAR[63:48], SS = STAR[63:48] + 8;
 * SYSRET loads SS = STAR[47:32] + 8, CS = STAR[47:32] + 16.
 * So kernel code must be followed by kernel data, and user data
 * must be followed by user code. */
#define GDT_KERNEL_CODE 0x08u
#define GDT_KERNEL_DATA 0x10u
#define GDT_USER_DATA   0x18u
#define GDT_USER_CODE   0x20u
#define GDT_TSS         0x28u

#define GDT_USER_DATA_SEL (GDT_USER_DATA | 3u)
#define GDT_USER_CODE_SEL (GDT_USER_CODE | 3u)

/* Install the proper 64-bit GDT + TSS (replaces the temporary
 * bootstrap GDT from boot.asm). Ring 0 stack = boot stack_top;
 * IST1 (double fault) gets a dedicated stack in gdt.c. */
void gdt_init(void);
