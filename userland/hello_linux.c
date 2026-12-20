/* Freestanding Linux x86_64 test binary (no libc): raw syscalls
 * only. Built with `gcc -static -nostdlib -no-pie` and packed into
 * the LunarPSD initrd; runs unmodified under the Vezer kernel. */

static long syscall3(long n, long a, long b, long c)
{
    long r;
    __asm__ volatile ("syscall"
                      : "=a"(r)
                      : "a"(n), "D"(a), "S"(b), "d"(c)
                      : "rcx", "r11", "memory");
    return r;
}

static unsigned long strlen_(const char *s)
{
    unsigned long n = 0;
    while (s[n])
        n++;
    return n;
}

static void print(const char *s)
{
    syscall3(1, 1, (long)s, (long)strlen_(s));
}

static void print_dec(long value)
{
    char buf[24];
    int i = 0;
    if (value < 0) {
        print("-");
        value = -value;
    }
    if (value == 0)
        buf[i++] = '0';
    while (value > 0) {
        buf[i++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (i > 0) {
        char c = buf[--i];
        syscall3(1, 1, (long)&c, 1);
    }
}

__asm__(".global _start\n"
        "_start:\n"
        "  movq %rsp, %rdi\n"
        "  call c_main\n"
        "  movq %rax, %rdi\n"
        "  movq $231, %rax\n"
        "  syscall\n"
        "  hlt\n");

long c_main(unsigned long *sp)
{
    long argc = (long)sp[0];
    char **argv = (char **)&sp[1];

    print("Hello from a Linux x86_64 binary!\n");
    print("argc = ");
    print_dec(argc);
    print("\n");
    if (argc > 1) {
        print("argv[1] = ");
        print(argv[1]);
        print("\n");
    }
    return 0;
}
