#pragma once
#include <stdint.h>

/* Shared with syscall.asm / isr.asm. */
extern uint64_t kernel_cr3;
extern uint64_t user_cr3;
extern uint64_t saved_user_rsp;
extern uint64_t kernel_saved_rsp;

/* Configure IA32_STAR/LSTAR/SFMASK and EFER.SCE for the Linux
 * x86_64 syscall ABI (RAX = number, RDI/RSI/RDX/R10/R8/R9 = args,
 * return in RAX). Call after gdt_init(). */
void syscall_init(void);

/* Enter Ring 3 at `entry` with `user_rsp`. Returns when the process
 * calls exit_group (or is killed), with the exit code in RAX. */
uint64_t user_enter(uint64_t entry, uint64_t user_rsp);

/* Terminate the current user process. Never returns. */
void user_exit(uint64_t code) __attribute__((noreturn));

/* The single C entry point for every syscall (called from
 * syscall.asm). Declared here for the assembly. */
uint64_t syscall_dispatch(uint64_t num, uint64_t a1, uint64_t a2,
                          uint64_t a3, uint64_t a4, uint64_t a5,
                          uint64_t a6);
