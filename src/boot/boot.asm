/* Vezer bootstrap: Multiboot2 header, 32-bit entry, identity paging,
 * transition to long mode, then call the 64-bit C kernel.
 * GAS, AT&T syntax. The GDT here is temporary: gdt.c installs the
 * proper M2 GDT/TSS in long mode, and interrupts stay off until then. */

    .section .multiboot2,"a"
    .align 8
    .global mb2_header_start
mb2_header_start:
    .long 0xe85250d6              /* Multiboot2 magic */
    .long 0                       /* architecture: i386 (protected mode entry) */
    .long mb2_header_end - mb2_header_start
    .long -(0xe85250d6 + 0 + (mb2_header_end - mb2_header_start))

    /* Framebuffer tag (type 5): request 1024x768x32. GRUB may hand
     * back a different mode (QEMU's VBE set can lack it); the C
     * driver accepts any width/height and 24 or 32 bpp, so that
     * fallback is graceful. */
    .align 8
    .short 5                      /* type */
    .short 0                      /* flags */
    .long 20                      /* size of this tag */
    .long 1024                    /* width  */
    .long 768                     /* height */
    .long 32                      /* depth  */

    /* End tag */
    .align 8
    .short 0
    .short 0
    .long 8
mb2_header_end:

    .section .data
    .align 8
    .global gdt_start
gdt_start:
    .quad 0x0000000000000000      /* null descriptor */
    .quad 0x00a09a000000ffff      /* 64-bit code: present, ring0, exec/read, L=1 */
    .quad 0x000092000000ffff      /* 64-bit data: present, ring0, read/write */
gdt_end:
    .global gdt_desc
gdt_desc:
    .word gdt_end - gdt_start - 1
    .long gdt_start

    .section .text
    .code32
    .global _start
_start:
    cli
    movl $stack_top, %esp
    movl %esp, %ebp

    /* GRUB enters with EAX = MB2 magic, EBX = Boot Information ptr.
     * Preserve both across the setup below. */
    movl %eax, mb2_magic
    movl %ebx, mb2_info

    /* Page-table entries are 64-bit: write low dword, zero high. */
    /* PML4[0] -> PDPT */
    movl $pdpt, %eax
    orl  $3, %eax
    movl %eax, pml4
    movl $0, pml4 + 4

    /* PDPT[0..3] -> PD[0..3] (identity-map the first 4 GiB).
     * The Multiboot2 framebuffer may live above 1 GiB on QEMU's
     * std VGA, so 1 GiB of 2 MiB pages is not assumed enough. */
    movl $pdpt, %edi
    movl $pd, %esi
    movl $4, %ecx
1:
    movl %esi, %eax
    orl  $3, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $4096, %esi
    addl $8, %edi
    loop 1b

    /* PD[*][*]: 2048 entries of 2 MiB huge pages,
     * phys = index * 2 MiB, flags = P | RW | PS. */
    movl $pd, %edi
    xorl %edx, %edx
    movl $2048, %ecx
2:
    movl %edx, %eax
    orl  $0x83, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $8, %edi
    addl $0x200000, %edx
    loop 2b

    lgdt gdt_desc

    /* CR3 = PML4 (must be loaded before enabling paging) */
    movl $pml4, %eax
    movl %eax, %cr3

    /* CR4.PAE */
    movl %cr4, %eax
    orl  $(1 << 5), %eax
    movl %eax, %cr4

    /* EFER.LME */
    movl $0xc0000080, %ecx
    rdmsr
    orl  $(1 << 8), %eax
    wrmsr

    /* CR0: PG | WP | PE */
    movl %cr0, %eax
    orl  $0x80010001, %eax
    movl %eax, %cr0

    /* Far jump into the 64-bit code segment (selector 8). */
    ljmp $8, $entry64

    .code64
    .global entry64
entry64:
    movw $16, %ax                 /* data segment selector */
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    movq $stack_top, %rsp
    movq $stack_top, %rbp

    movl mb2_info, %edi           /* kmain(uint64_t mb2_info, uint64_t mb2_magic) */
    movl mb2_magic, %esi
    call kmain

.halt:
    cli
    hlt
    jmp .halt

    .section .bss
    .align 4096
pml4:
    .skip 4096
pdpt:
    .skip 4096
pd:
    .skip 16384                   /* 4 PD tables x 512 entries x 8 bytes = first 4 GiB */

    .align 16
stack_bottom:
    .skip 65536                   /* 64 KiB: deep call chains (lpkg install recursion, editor) */
    .global stack_top
stack_top:

mb2_magic:
    .skip 4
mb2_info:
    .skip 4
