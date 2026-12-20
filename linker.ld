ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5); /* R + X */
    data PT_LOAD FLAGS(6); /* RW */
}

SECTIONS
{
    /* Multiboot2/GRUB loads the kernel at 1 MiB. The header must be
     * in the first LOAD segment (and within the first 32 KiB of the
     * file) so GRUB's header scan always finds it. */
    . = 0x100000;
    __kernel_start = .;

    .multiboot2 ALIGN(8) : {
        *(.multiboot2)
    } :text

    .text : {
        *(.text .text.*)
    } :text

    .rodata : {
        *(.rodata .rodata.*)
    } :text

    .data : {
        *(.data .data.*)
    } :data

    .bss ALIGN(4096) : {
        *(.bss .bss.*)
        *(COMMON)
        __kernel_end = .;
    } :data

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
