/* Freestanding Linux x86_64 file test (no libc): opens/reads
 * /etc/motd, then creates /home/from_linux.txt through openat,
 * writes it, reopens and prints it back. */

static long syscall3(long n, long a, long b, long c)
{
    long r;
    __asm__ volatile ("syscall"
                      : "=a"(r)
                      : "a"(n), "D"(a), "S"(b), "d"(c)
                      : "rcx", "r11", "memory");
    return r;
}

static long syscall4(long n, long a, long b, long c, long d)
{
    register long r10 __asm__("r10") = d;
    long r;
    __asm__ volatile ("syscall"
                      : "=a"(r)
                      : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10)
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

static void print_signed(long value)
{
    char buf[24];
    int i = 0;
    int negative = value < 0;
    unsigned long v = negative ? (unsigned long)(-value) : (unsigned long)value;
    if (v == 0)
        buf[i++] = '0';
    while (v > 0) {
        buf[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    if (negative)
        print("-");
    while (i > 0) {
        char c = buf[--i];
        syscall3(1, 1, (long)&c, 1);
    }
}

#define AT_FDCWD (-100)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0x40
#define O_TRUNC 0x200

__asm__(".global _start\n"
        "_start:\n"
        "  call c_main\n"
        "  movq %rax, %rdi\n"
        "  movq $231, %rax\n"
        "  syscall\n"
        "  hlt\n");

long c_main(void)
{
    char buf[256];

    print("== reading /etc/motd through openat/read ==\n");
    long fd = syscall4(257, AT_FDCWD, (long)"/etc/motd", O_RDONLY, 0);
    print("openat(/etc/motd) = ");
    print_signed(fd);
    print("\n");
    if (fd >= 0) {
        long n = syscall3(0, fd, (long)buf, (long)sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            print(buf);
        }
        syscall3(3, fd, 0, 0);
    }

    print("== writing /home/from_linux.txt ==\n");
    long wfd = syscall4(257, AT_FDCWD, (long)"/home/from_linux.txt",
                        O_WRONLY | O_CREAT | O_TRUNC, 0644);
    print("openat(create) = ");
    print_signed(wfd);
    print("\n");
    if (wfd >= 0) {
        const char *text = "written by a Linux binary running on Vezer\n";
        long w = syscall3(1, wfd, (long)text, (long)strlen_(text));
        print("write returned ");
        print_signed(w);
        print("\n");
        syscall3(3, wfd, 0, 0);
    }

    print("== reading it back ==\n");
    long rfd = syscall4(257, AT_FDCWD, (long)"/home/from_linux.txt", O_RDONLY, 0);
    if (rfd >= 0) {
        long n = syscall3(0, rfd, (long)buf, (long)sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            print(buf);
        }
        syscall3(3, rfd, 0, 0);
    }
    print("file_test done\n");
    return 0;
}
