/* Interrupt stubs (GAS, 64-bit). Every stub leaves the stack in
 * the shape struct interrupt_frame expects: [vector][error][rip...]
 * (dummy error=0 for vectors that don't push one), then jumps to
 * interrupt_common, which pushes all GPRs and dispatches:
 * vector < 32 -> exception_handler, else irq_dispatcher. */

    .text
    .code64

    .macro STUB_EXC_NOERR n
    .global isr_exception_\n
isr_exception_\n:
    pushq $0
    pushq $\n
    jmp interrupt_common
    .endm

    .macro STUB_EXC_ERR n
    .global isr_exception_\n
isr_exception_\n:
    pushq $\n
    jmp interrupt_common
    .endm

    .macro STUB_IRQ n
    .global isr_irq_\n
isr_irq_\n:
    pushq $0
    pushq $(32 + \n)
    jmp interrupt_common
    .endm

    /* CPU exceptions 0-31 (error-code vectors marked ERR). */
    STUB_EXC_NOERR 0
    STUB_EXC_NOERR 1
    STUB_EXC_NOERR 2
    STUB_EXC_NOERR 3
    STUB_EXC_NOERR 4
    STUB_EXC_NOERR 5
    STUB_EXC_NOERR 6
    STUB_EXC_NOERR 7
    STUB_EXC_ERR   8
    STUB_EXC_ERR   9
    STUB_EXC_ERR   10
    STUB_EXC_ERR   11
    STUB_EXC_ERR   12
    STUB_EXC_ERR   13
    STUB_EXC_ERR   14
    STUB_EXC_NOERR 15
    STUB_EXC_NOERR 16
    STUB_EXC_ERR   17
    STUB_EXC_NOERR 18
    STUB_EXC_NOERR 19
    STUB_EXC_NOERR 20
    STUB_EXC_ERR   21
    STUB_EXC_NOERR 22
    STUB_EXC_NOERR 23
    STUB_EXC_NOERR 24
    STUB_EXC_NOERR 25
    STUB_EXC_NOERR 26
    STUB_EXC_NOERR 27
    STUB_EXC_NOERR 28
    STUB_EXC_NOERR 29
    STUB_EXC_NOERR 30
    STUB_EXC_NOERR 31

    /* Hardware IRQs 0-15 -> vectors 32-47. */
    STUB_IRQ 0
    STUB_IRQ 1
    STUB_IRQ 2
    STUB_IRQ 3
    STUB_IRQ 4
    STUB_IRQ 5
    STUB_IRQ 6
    STUB_IRQ 7
    STUB_IRQ 8
    STUB_IRQ 9
    STUB_IRQ 10
    STUB_IRQ 11
    STUB_IRQ 12
    STUB_IRQ 13
    STUB_IRQ 14
    STUB_IRQ 15

    .global interrupt_common
interrupt_common:
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, %rdi               /* frame pointer argument */
    movq 120(%rdi), %rax          /* frame->vector */

    /* Interrupted Ring 3? Then the user page tables are active:
     * switch to the kernel ones for the handler. They are restored
     * right before iretq. */
    movq 144(%rdi), %rdx          /* frame->cs */
    testq $3, %rdx
    jz .Lkernel_cr3
    movq kernel_cr3(%rip), %rdx
    movq %rdx, %cr3
.Lkernel_cr3:

    movq %rsp, %rbp
    andq $-16, %rsp               /* SysV stack alignment for the call */
    cmpq $32, %rax
    jb .Lexception
    call irq_dispatcher
    jmp .Ldone
.Lexception:
    call exception_handler
.Ldone:
    movq %rbp, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    popq %rdx
    popq %rcx
    /* Stack now: [rax][vector][error][rip][cs][rflags][rsp][ss].
     * RAX is still saved, so it can be used as scratch. */
    testq $3, 32(%rsp)            /* returning to Ring 3? */
    jz .Lkernel_iret
    movq user_cr3(%rip), %rax
    movq %rax, %cr3
.Lkernel_iret:
    popq %rax
    addq $16, %rsp                /* drop vector + error_code */
    iretq

    .extern kernel_cr3
    .extern user_cr3

    .section .rodata
    .align 8
    .global isr_stub_table
isr_stub_table:
    .quad isr_exception_0
    .quad isr_exception_1
    .quad isr_exception_2
    .quad isr_exception_3
    .quad isr_exception_4
    .quad isr_exception_5
    .quad isr_exception_6
    .quad isr_exception_7
    .quad isr_exception_8
    .quad isr_exception_9
    .quad isr_exception_10
    .quad isr_exception_11
    .quad isr_exception_12
    .quad isr_exception_13
    .quad isr_exception_14
    .quad isr_exception_15
    .quad isr_exception_16
    .quad isr_exception_17
    .quad isr_exception_18
    .quad isr_exception_19
    .quad isr_exception_20
    .quad isr_exception_21
    .quad isr_exception_22
    .quad isr_exception_23
    .quad isr_exception_24
    .quad isr_exception_25
    .quad isr_exception_26
    .quad isr_exception_27
    .quad isr_exception_28
    .quad isr_exception_29
    .quad isr_exception_30
    .quad isr_exception_31
    .quad isr_irq_0
    .quad isr_irq_1
    .quad isr_irq_2
    .quad isr_irq_3
    .quad isr_irq_4
    .quad isr_irq_5
    .quad isr_irq_6
    .quad isr_irq_7
    .quad isr_irq_8
    .quad isr_irq_9
    .quad isr_irq_10
    .quad isr_irq_11
    .quad isr_irq_12
    .quad isr_irq_13
    .quad isr_irq_14
    .quad isr_irq_15
