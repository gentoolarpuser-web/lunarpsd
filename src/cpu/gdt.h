#pragma once

/* Selectors in the M2 GDT. */
#define GDT_KERNEL_CODE 0x08u
#define GDT_KERNEL_DATA 0x10u
#define GDT_USER_CODE   0x18u
#define GDT_USER_DATA   0x20u
#define GDT_TSS         0x28u

/* Install the proper 64-bit GDT + TSS (replaces the temporary
 * bootstrap GDT from boot.asm). Ring 0 stack = boot stack_top;
 * IST1 (double fault) gets a dedicated stack in gdt.c. */
void gdt_init(void);
