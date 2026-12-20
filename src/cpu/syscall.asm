/* Ring-3 entry/exit (GAS, 64-bit).
 *
 * syscall_entry: SYSCALL lands here with IF cleared by SFMASK.
 *   The CPU does NOT switch stacks for SYSCALL, so we save the user
 *   RSP globally and move to the dedicated entry stack. Then we
 *   switch to the kernel page tables (the user ones only map the
 *   kernel entry code/stack identity plus the user address space).
 *
 * user_enter: saves the kernel context, switches CR3 to the process
 *   tables and iretq's to Ring 3.
 * user_exit: abandons the entry stack, restores the saved kernel
 *   context and returns from user_enter with the exit code in RAX.
 */

    .text
    .code64

    .extern syscall_dispatch
    .extern kernel_cr3
    .extern user_cr3
    .extern saved_user_rsp
    .extern kernel_saved_rsp
    .extern user_entry_stack_top

    .global syscall_entry
syscall_entry:
    movq %rsp, saved_user_rsp(%rip)
    movq user_entry_stack_top(%rip), %rsp

    /* Save every GPR the Linux ABI says must survive the syscall
     * (all except RAX/RCX/R11; RCX/R11 are clobbered by SYSCALL
     * itself). 14 pushes keep the stack 16-byte aligned. */
    pushq %rcx                 /* user return RIP */
    pushq %r11                 /* user RFLAGS */
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    pushq %rdi
    pushq %rsi
    pushq %rdx
    pushq %r8
    pushq %r9
    pushq %r10

    pushq %rax
    movq kernel_cr3(%rip), %rax
    movq %rax, %cr3
    popq %rax

    /* Rearrange into the C ABI:
     *   dispatch(num, a1, a2, a3, a4, a5, a6)
     * user: num=RAX a1=RDI a2=RSI a3=RDX a4=R10 a5=R8 a6=R9 */
    subq $8, %rsp              /* keep the stack 16-byte aligned */
    pushq %r9                  /* a6 (7th argument) */
    movq %r8, %r9              /* a5 */
    movq %r10, %r8             /* a4 */
    movq %rdx, %rcx            /* a3 */
    movq %rsi, %rdx            /* a2 */
    movq %rdi, %rsi            /* a1 */
    movq %rax, %rdi            /* num */

    call syscall_dispatch
    addq $16, %rsp

    popq %r10
    popq %r9
    popq %r8
    popq %rdx
    popq %rsi
    popq %rdi
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx

    pushq %rax
    movq user_cr3(%rip), %rax
    movq %rax, %cr3
    popq %rax

    /* Return with IRETQ rather than SYSRETQ: iretq restores exactly
     * the segments we chose (QEMU's SYSRET leaves SS at RPL 0,
     * which the next iretq back to Ring 3 would reject). */
    popq %r11                  /* user RFLAGS */
    popq %rcx                  /* user RIP */
    pushq $0x1B                /* user SS  (user data) */
    pushq saved_user_rsp(%rip) /* user RSP */
    pushq %r11                 /* RFLAGS */
    pushq $0x23                /* user CS  (user code) */
    pushq %rcx                 /* user RIP */
    iretq

    .global user_enter
user_enter:                    /* rdi = entry RIP, rsi = user RSP */
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, kernel_saved_rsp(%rip)

    cli
    movq user_cr3(%rip), %rax
    movq %rax, %cr3

    pushq $0x1B                /* user SS  (user data) */
    pushq %rsi                 /* user RSP */
    pushq $0x246               /* RFLAGS: IF=1, reserved bit 1 */
    pushq $0x23                /* user CS  (user code) */
    pushq %rdi                 /* user RIP */
    iretq

    .global user_exit
user_exit:                     /* rdi = exit code; does not return */
    movq kernel_saved_rsp(%rip), %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    movq %rdi, %rax
    sti                        /* back on the shell's kernel stack */
    ret
