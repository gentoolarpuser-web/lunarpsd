/* lunarbox - the LunarPSD multicall userland toolbox.
 *
 * One freestanding static x86_64 Linux ELF (no libc); every package in
 * the lpkg repo ships a copy as /bin/<applet> and dispatches on argv[0]
 * (or `lunarbox <applet> ...`). Only syscalls the Vezer kernel serves
 * are used: read, write, openat, close, fstat, getdents64, mkdirat,
 * unlinkat, sysinfo, exit_group.
 */

typedef long ssize_t;
typedef unsigned long size_t;

static long syscall0(long n)
{
    long r;
    __asm__ volatile ("syscall" : "=a"(r) : "a"(n) : "rcx", "r11", "memory");
    return r;
}

static long syscall1(long n, long a)
{
    long r;
    __asm__ volatile ("syscall" : "=a"(r) : "a"(n), "D"(a) : "rcx", "r11", "memory");
    return r;
}

static long syscall2(long n, long a, long b)
{
    long r;
    __asm__ volatile ("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b)
                      : "rcx", "r11", "memory");
    return r;
}

static long syscall3(long n, long a, long b, long c)
{
    long r;
    __asm__ volatile ("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c)
                      : "rcx", "r11", "memory");
    return r;
}

static long syscall4(long n, long a, long b, long c, long d)
{
    register long r10 __asm__("r10") = d;
    long r;
    __asm__ volatile ("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c),
                      "r"(r10) : "rcx", "r11", "memory");
    return r;
}

#define SYS_READ 0
#define SYS_WRITE 1
#define SYS_FSTAT 5
#define SYS_SYSINFO 99
#define SYS_GETDENTS64 217
#define SYS_EXIT_GROUP 231
#define SYS_OPENAT 257
#define SYS_MKDIRAT 258
#define SYS_UNLINKAT 263

#define AT_FDCWD (-100)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0x40
#define O_TRUNC 0x200
#define AT_REMOVEDIR 0x200

/* --- tiny libc ------------------------------------------------------ */

static size_t k_strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

static int k_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int k_strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i])
            return (unsigned char)a[i] - (unsigned char)b[i];
        if (!a[i])
            return 0;
    }
    return 0;
}

static void k_memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
}

static void k_strcpy(char *dst, const char *src)
{
    while ((*dst++ = *src++))
        ;
}

/* GCC may emit calls to these even with -fno-builtin (e.g. for
 * aggregate initialisers), so a freestanding binary defines them. */
void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    for (size_t i = 0; i < n; i++)
        d[i] = (unsigned char)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s) {
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; i--)
            d[i - 1] = s[i - 1];
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i])
            return (int)x[i] - (int)y[i];
    return 0;
}

/* --- I/O ------------------------------------------------------------ */

static long out_fd = 1;

static void out_raw(const char *s, size_t n)
{
    long done = 0;
    while (done < (long)n) {
        long w = syscall3(SYS_WRITE, out_fd, (long)(s + done), (long)n - done);
        if (w <= 0)
            return;
        done += w;
    }
}

static void out_str(const char *s)
{
    out_raw(s, k_strlen(s));
}

static void out_char(char c)
{
    out_raw(&c, 1);
}

static void out_num(long v)
{
    char buf[24];
    int i = 0;
    unsigned long u;
    if (v < 0) {
        out_char('-');
        u = (unsigned long)(-(v + 1)) + 1;
    } else {
        u = (unsigned long)v;
    }
    if (u == 0)
        buf[i++] = '0';
    while (u) {
        buf[i++] = (char)('0' + u % 10);
        u /= 10;
    }
    while (i > 0)
        out_char(buf[--i]);
}

static void out_hex(unsigned long v)
{
    static const char digits[] = "0123456789abcdef";
    char buf[16];
    int i = 0;
    out_str("0x");
    if (v == 0) {
        out_char('0');
        return;
    }
    while (v) {
        buf[i++] = digits[v & 0xF];
        v >>= 4;
    }
    while (i > 0)
        out_char(buf[--i]);
}

static void out_line(const char *s)
{
    out_str(s);
    out_char('\n');
}

static int read_all(int fd, char *buf, int max)
{
    int total = 0;
    while (total < max - 1) {
        long n = syscall3(SYS_READ, fd, (long)(buf + total), max - 1 - total);
        if (n <= 0)
            break;
        total += (int)n;
    }
    buf[total] = '\0';
    return total;
}

static int open_path(const char *path, long flags, long mode)
{
    long r = syscall4(SYS_OPENAT, AT_FDCWD, (long)path, flags, mode);
    return (int)r;
}

static int close_fd(int fd)
{
    return (int)syscall1(3, fd);
}

static unsigned long parse_num(const char *s)
{
    unsigned long v = 0;
    int base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    }
    for (;; s++) {
        int d;
        if (*s >= '0' && *s <= '9')
            d = *s - '0';
        else if (base == 16 && *s >= 'a' && *s <= 'f')
            d = *s - 'a' + 10;
        else if (base == 16 && *s >= 'A' && *s <= 'F')
            d = *s - 'A' + 10;
        else
            break;
        v = v * (unsigned long)base + (unsigned long)d;
    }
    return v;
}

static long parse_signed(const char *s)
{
    int neg = 0;
    if (*s == '-') {
        neg = 1;
        s++;
    }
    long v = (long)parse_num(s);
    return neg ? -v : v;
}

/* Random: no RTC, so seed from the address space and tick-ish input. */
static unsigned long rng_state = 0x9E3779B97F4A7C15ul;

static unsigned long rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static void rnd_seed(int argc)
{
    rng_state ^= (unsigned long)&rng_state ^ ((unsigned long)argc << 32);
    rnd();
}

/* --- applets: numeric ----------------------------------------------- */

static int a_hello(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    out_line("Hello from lunarbox on LunarPSD!");
    return 0;
}

static int a_fib(int argc, char **argv)
{
    long n = argc > 1 ? parse_signed(argv[1]) : 10;
    if (n < 0)
        return 1;
    unsigned long a = 0, b = 1;
    for (long i = 0; i < n; i++) {
        out_num((long)a);
        out_char(i + 1 == n ? '\n' : ' ');
        unsigned long t = a + b;
        a = b;
        b = t;
    }
    if (n == 0)
        out_char('\n');
    return 0;
}

static int is_prime_num(unsigned long n)
{
    if (n < 2)
        return 0;
    for (unsigned long d = 2; d * d <= n; d++)
        if (n % d == 0)
            return 0;
    return 1;
}

static int a_prime(int argc, char **argv)
{
    long limit = argc > 1 ? parse_signed(argv[1]) : 50;
    if (limit < 0)
        return 1;
    for (long n = 2; n <= limit; n++)
        if (is_prime_num((unsigned long)n))
            { out_num(n); out_char(' '); }
    out_char('\n');
    return 0;
}

static int a_hex(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: hex <number>   (decimal in, hex out; 0x input -> decimal)");
        return 1;
    }
    const char *s = argv[1];
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        out_num((long)parse_num(s));
    else
        out_hex(parse_num(s));
    out_char('\n');
    return 0;
}

static int a_ascii(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    out_line("dec hex chr");
    for (int c = 32; c < 127; c++) {
        out_num(c);
        out_str("  ");
        out_hex((unsigned long)c);
        out_str(" ");
        out_char((char)c);
        out_char('\n');
    }
    return 0;
}

static int a_dice(int argc, char **argv)
{
    rnd_seed(argc);
    long sides = argc > 1 ? parse_signed(argv[1]) : 6;
    if (sides < 2)
        sides = 6;
    out_num((long)(rnd() % (unsigned long)sides) + 1);
    out_char('\n');
    return 0;
}

static int a_coin(int argc, char **argv)
{
    rnd_seed(argc);
    out_line((rnd() & 1) ? "heads" : "tails");
    return 0;
}

static int a_rand(int argc, char **argv)
{
    rnd_seed(argc);
    long max = argc > 1 ? parse_signed(argv[1]) : 100;
    if (max <= 0)
        max = 100;
    out_num((long)(rnd() % (unsigned long)max));
    out_char('\n');
    return 0;
}

static int a_true(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return 0;
}

static int a_false(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return 1;
}

static int a_pow(int argc, char **argv)
{
    long base = argc > 1 ? parse_signed(argv[1]) : 2;
    long exp = argc > 2 ? parse_signed(argv[2]) : 10;
    unsigned long acc = 1;
    for (long i = 0; i < exp; i++)
        acc *= (unsigned long)base;
    out_num((long)acc);
    out_char('\n');
    return 0;
}

static int a_gcd(int argc, char **argv)
{
    unsigned long a = argc > 1 ? parse_num(argv[1]) : 12;
    unsigned long b = argc > 2 ? parse_num(argv[2]) : 18;
    while (b) {
        unsigned long t = a % b;
        a = b;
        b = t;
    }
    out_num((long)a);
    out_char('\n');
    return 0;
}

static int a_lcm(int argc, char **argv)
{
    unsigned long a = argc > 1 ? parse_num(argv[1]) : 4;
    unsigned long b = argc > 2 ? parse_num(argv[2]) : 6;
    unsigned long x = a, y = b;
    while (y) {
        unsigned long t = x % y;
        x = y;
        y = t;
    }
    out_num((long)(x ? (a / x) * b : 0));
    out_char('\n');
    return 0;
}

static int a_factor(int argc, char **argv)
{
    unsigned long n = argc > 1 ? parse_num(argv[1]) : 360;
    out_num((long)n);
    out_str(" =");
    for (unsigned long d = 2; d * d <= n; d++) {
        while (n % d == 0) {
            out_str(" ");
            out_num((long)d);
            n /= d;
        }
    }
    if (n > 1) {
        out_str(" ");
        out_num((long)n);
    }
    out_char('\n');
    return 0;
}

static int a_sqrt(int argc, char **argv)
{
    unsigned long n = argc > 1 ? parse_num(argv[1]) : 144;
    unsigned long lo = 0, hi = n;
    while (lo < hi) {
        unsigned long mid = (lo + hi + 1) / 2;
        if (mid * mid <= n)
            lo = mid;
        else
            hi = mid - 1;
    }
    out_num((long)lo);
    out_char('\n');
    return 0;
}

static int a_seq(int argc, char **argv)
{
    long start = 1, end = 10, step = 1;
    if (argc == 2) {
        end = parse_signed(argv[1]);
    } else if (argc >= 3) {
        start = parse_signed(argv[1]);
        end = parse_signed(argv[2]);
        if (argc > 3)
            step = parse_signed(argv[3]);
    }
    if (step == 0)
        return 1;
    for (long i = start; (step > 0) ? i <= end : i >= end; i += step) {
        out_num(i);
        out_char('\n');
    }
    return 0;
}

static int a_sum(int argc, char **argv)
{
    long total = 0;
    for (int i = 1; i < argc; i++)
        total += parse_signed(argv[i]);
    out_num(total);
    out_char('\n');
    return 0;
}

static int a_max(int argc, char **argv)
{
    long best = argc > 1 ? parse_signed(argv[1]) : 0;
    for (int i = 2; i < argc; i++) {
        long v = parse_signed(argv[i]);
        if (v > best)
            best = v;
    }
    out_num(best);
    out_char('\n');
    return 0;
}

static int a_min(int argc, char **argv)
{
    long best = argc > 1 ? parse_signed(argv[1]) : 0;
    for (int i = 2; i < argc; i++) {
        long v = parse_signed(argv[i]);
        if (v < best)
            best = v;
    }
    out_num(best);
    out_char('\n');
    return 0;
}

static int a_abs(int argc, char **argv)
{
    long v = argc > 1 ? parse_signed(argv[1]) : 0;
    out_num(v < 0 ? -v : v);
    out_char('\n');
    return 0;
}

static int a_isodd(int argc, char **argv)
{
    long v = argc > 1 ? parse_signed(argv[1]) : 0;
    out_line((v & 1) ? "odd" : "even");
    return (v & 1) ? 0 : 1;
}

static int a_iseven(int argc, char **argv)
{
    long v = argc > 1 ? parse_signed(argv[1]) : 0;
    out_line((v & 1) ? "odd" : "even");
    return (v & 1) ? 1 : 0;
}

static int a_bitcount(int argc, char **argv)
{
    unsigned long v = argc > 1 ? parse_num(argv[1]) : 0;
    int n = 0;
    while (v) {
        n += (int)(v & 1);
        v >>= 1;
    }
    out_num(n);
    out_char('\n');
    return 0;
}

static int a_binary(int argc, char **argv)
{
    unsigned long v = argc > 1 ? parse_num(argv[1]) : 0;
    char buf[70];
    int i = 0;
    if (v == 0)
        buf[i++] = '0';
    while (v) {
        buf[i++] = (char)('0' + (v & 1));
        v >>= 1;
    }
    while (i > 0)
        out_char(buf[--i]);
    out_char('\n');
    return 0;
}

static int a_octal(int argc, char **argv)
{
    unsigned long v = argc > 1 ? parse_num(argv[1]) : 0;
    char buf[24];
    int i = 0;
    if (v == 0)
        buf[i++] = '0';
    while (v) {
        buf[i++] = (char)('0' + (v & 7));
        v >>= 3;
    }
    while (i > 0)
        out_char(buf[--i]);
    out_char('\n');
    return 0;
}

static int a_dectohex(int argc, char **argv)
{
    out_hex(argc > 1 ? parse_num(argv[1]) : 0);
    out_char('\n');
    return 0;
}

static int a_hextodec(int argc, char **argv)
{
    out_num(argc > 1 ? (long)parse_num(argv[1]) : 0);
    out_char('\n');
    return 0;
}

/* Expression evaluator: + - * / % and parentheses. */
static const char *calc_p;

static long calc_expr(void);

static long calc_primary(void)
{
    while (*calc_p == ' ')
        calc_p++;
    if (*calc_p == '(') {
        calc_p++;
        long v = calc_expr();
        while (*calc_p == ' ')
            calc_p++;
        if (*calc_p == ')')
            calc_p++;
        return v;
    }
    int neg = 0;
    if (*calc_p == '-') { neg = 1; calc_p++; }
    if (*calc_p == '+') calc_p++;
    unsigned long v = 0;
    int base = 10;
    if (calc_p[0] == '0' && (calc_p[1] == 'x' || calc_p[1] == 'X')) { base = 16; calc_p += 2; }
    while (1) {
        int d;
        char c = *calc_p;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = v * (unsigned long)base + (unsigned long)d;
        calc_p++;
    }
    return neg ? -(long)v : (long)v;
}

static long calc_term(void)
{
    long v = calc_primary();
    for (;;) {
        while (*calc_p == ' ')
            calc_p++;
        char op = *calc_p;
        if (op != '*' && op != '/' && op != '%')
            return v;
        calc_p++;
        long r = calc_primary();
        if ((op == '/' || op == '%') && r == 0) {
            out_line("calc: division by zero");
            return 0;
        }
        if (op == '*') v *= r;
        else if (op == '/') v /= r;
        else v %= r;
    }
}

static long calc_expr(void)
{
    long v = calc_term();
    for (;;) {
        while (*calc_p == ' ')
            calc_p++;
        char op = *calc_p;
        if (op != '+' && op != '-')
            return v;
        calc_p++;
        long r = calc_term();
        v = (op == '+') ? v + r : v - r;
    }
}

static int a_calc(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: calc <expr>   e.g. calc 0x1000 + 512");
        return 1;
    }
    char expr[256];
    int n = 0;
    for (int i = 1; i < argc && n < 250; i++) {
        if (i > 1)
            expr[n++] = ' ';
        for (const char *s = argv[i]; *s && n < 250; s++)
            expr[n++] = *s;
    }
    expr[n] = '\0';
    calc_p = expr;
    long v = calc_expr();
    out_num(v);
    out_str(" (");
    out_hex((unsigned long)v);
    out_line(")");
    return 0;
}

/* --- applets: text -------------------------------------------------- */

static char g_in[16384];
static int g_in_len;

static int load_text(int argc, char **argv, int argi)
{
    g_in_len = 0;
    if (argc > argi && k_strcmp(argv[argi], "-") != 0) {
        int fd = open_path(argv[argi], O_RDONLY, 0);
        if (fd < 0) {
            out_str(argv[argi]);
            out_line(": cannot open");
            return -1;
        }
        g_in_len = read_all(fd, g_in, sizeof(g_in));
        close_fd(fd);
        return g_in_len;
    }
    g_in_len = read_all(0, g_in, sizeof(g_in));
    return g_in_len;
}

static char *next_line(char **cursor)
{
    char *p = *cursor;
    if (!p || !*p)
        return 0;
    char *line = p;
    while (*p && *p != '\n')
        p++;
    if (*p == '\n') {
        *p = '\0';
        p++;
    }
    *cursor = p;
    return line;
}

static int a_echo(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (i > 1)
            out_char(' ');
        out_str(argv[i]);
    }
    out_char('\n');
    return 0;
}

static int a_cat(int argc, char **argv)
{
    if (argc < 2) {
        if (load_text(argc, argv, 1) < 0)
            return 1;
        out_raw(g_in, (size_t)g_in_len);
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        if (load_text(argc, argv, i) < 0)
            return 1;
        out_raw(g_in, (size_t)g_in_len);
    }
    return 0;
}

static int a_wc(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    long lines = 0, words = 0, chars = g_in_len;
    int in_word = 0;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c == '\n')
            lines++;
        if (c == ' ' || c == '\t' || c == '\n')
            in_word = 0;
        else if (!in_word) {
            in_word = 1;
            words++;
        }
    }
    out_num(lines);
    out_char(' ');
    out_num(words);
    out_char(' ');
    out_num(chars);
    out_char('\n');
    return 0;
}

static int a_head(int argc, char **argv)
{
    long n = 10;
    int argi = 1;
    if (argc > 1 && argv[1][0] >= '0' && argv[1][0] <= '9') {
        n = parse_signed(argv[1]);
        argi = 2;
    }
    if (load_text(argc, argv, argi) < 0)
        return 1;
    char *cur = g_in;
    for (long i = 0; i < n; i++) {
        char *line = next_line(&cur);
        if (!line)
            break;
        out_line(line);
    }
    return 0;
}

static int a_tail(int argc, char **argv)
{
    long n = 10;
    int argi = 1;
    if (argc > 1 && argv[1][0] >= '0' && argv[1][0] <= '9') {
        n = parse_signed(argv[1]);
        argi = 2;
    }
    if (load_text(argc, argv, argi) < 0)
        return 1;
    /* Collect line starts, then print the last n. */
    static int starts[1024];
    int count = 0;
    starts[count++] = 0;
    for (int i = 0; i < g_in_len && count < 1024; i++)
        if (g_in[i] == '\n' && i + 1 < g_in_len)
            starts[count++] = i + 1;
    int from = count - (int)n;
    if (from < 0)
        from = 0;
    for (int i = from; i < count; i++) {
        char *cur = g_in + starts[i];
        char *line = next_line(&cur);
        if (line)
            out_line(line);
    }
    return 0;
}

static int a_grep(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: grep <pattern> [file]");
        return 1;
    }
    if (load_text(argc, argv, 2) < 0)
        return 1;
    const char *needle = argv[1];
    char *cur = g_in;
    char *line;
    int matched = 0;
    while ((line = next_line(&cur)) != 0) {
        const char *p = line;
        while (*p) {
            if (k_strncmp(p, needle, k_strlen(needle)) == 0) {
                out_line(line);
                matched = 1;
                break;
            }
            p++;
        }
    }
    return matched ? 0 : 1;
}

#define MAX_LINES 256

static int split_lines(char lines[MAX_LINES][160])
{
    int count = 0;
    char *cur = g_in;
    char *line;
    while ((line = next_line(&cur)) != 0 && count < MAX_LINES) {
        int n = 0;
        while (line[n] && n < 159) {
            lines[count][n] = line[n];
            n++;
        }
        lines[count][n] = '\0';
        count++;
    }
    return count;
}

static int a_sort(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    static char lines[MAX_LINES][160];
    int count = split_lines(lines);
    for (int i = 1; i < count; i++) {
        char tmp[160];
        k_strcpy(tmp, lines[i]);
        int j = i - 1;
        while (j >= 0 && k_strcmp(lines[j], tmp) > 0) {
            k_strcpy(lines[j + 1], lines[j]);
            j--;
        }
        k_strcpy(lines[j + 1], tmp);
    }
    for (int i = 0; i < count; i++)
        out_line(lines[i]);
    return 0;
}

static int a_uniq(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    char prev[160] = "";
    while ((line = next_line(&cur)) != 0) {
        if (k_strcmp(prev, line) != 0) {
            out_line(line);
            k_strcpy(prev, line);
        }
    }
    return 0;
}

static int a_tr(int argc, char **argv)
{
    if (argc < 3) {
        out_line("usage: tr <set1> <set2>   (single chars or a-z ranges)");
        return 1;
    }
    if (load_text(argc, argv, 3) < 0)
        return 1;
    const char *from = argv[1];
    const char *to = argv[2];
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        int matched = 0;
        for (const char *f = from; *f; f++) {
            if (f[1] == '-' && f[2]) {
                if (c >= f[0] && c <= f[2]) {
                    long idx = c - f[0];
                    long tlen = (long)k_strlen(to);
                    if (tlen > 0)
                        c = to[idx < tlen ? idx : tlen - 1];
                    matched = 1;
                    break;
                }
                f += 2;
            } else if (*f == c) {
                long idx = f - from;
                long tlen = (long)k_strlen(to);
                if (tlen > 0)
                    c = to[idx < tlen ? idx : tlen - 1];
                matched = 1;
                break;
            }
        }
        (void)matched;
        out_char(c);
    }
    return 0;
}

static int a_cut(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: cut <n> [file]          first n chars per line");
        out_line("       cut -d <delim> -f <n>   nth field");
        return 1;
    }
    if (argv[1][0] == '-' && argv[1][1] == 'd' && argc > 4) {
        char delim = argv[2][0];
        long field = parse_signed(argv[4]);
        if (load_text(argc, argv, 5) < 0)
            return 1;
        char *cur = g_in;
        char *line;
        while ((line = next_line(&cur)) != 0) {
            long idx = 1;
            char *p = line;
            char *start = line;
            while (1) {
                if (*p == delim || *p == '\0') {
                    if (idx == field) {
                        for (char *q = start; q < p; q++)
                            out_char(*q);
                        out_char('\n');
                        break;
                    }
                    idx++;
                    if (*p == '\0')
                        break;
                    start = p + 1;
                }
                p++;
            }
        }
        return 0;
    }
    long n = parse_signed(argv[1]);
    if (load_text(argc, argv, 2) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    while ((line = next_line(&cur)) != 0) {
        for (long i = 0; line[i] && i < n; i++)
            out_char(line[i]);
        out_char('\n');
    }
    return 0;
}

static int a_rev(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = g_in_len - 1; i >= 0; i--)
        out_char(g_in[i]);
    return 0;
}

static int a_nl(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    long number = 1;
    while ((line = next_line(&cur)) != 0) {
        out_num(number++);
        out_char('\t');
        out_line(line);
    }
    return 0;
}

static int a_tac(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    static char lines[MAX_LINES][160];
    int count = split_lines(lines);
    for (int i = count - 1; i >= 0; i--)
        out_line(lines[i]);
    return 0;
}

static int a_tee(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: tee <file>   (copy stdin to file and stdout)");
        return 1;
    }
    int fd = open_path(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        out_line("tee: cannot open");
        return 1;
    }
    if (load_text(argc, argv, argc) < 0)
        return 1;
    syscall3(SYS_WRITE, fd, (long)g_in, g_in_len);
    out_raw(g_in, (size_t)g_in_len);
    close_fd(fd);
    return 0;
}

static int a_upper(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        out_char((c >= 'a' && c <= 'z') ? (char)(c - 32) : c);
    }
    return 0;
}

static int a_lower(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        out_char((c >= 'A' && c <= 'Z') ? (char)(c + 32) : c);
    }
    return 0;
}

static int a_capitalize(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    int start = 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c == ' ' || c == '\n' || c == '\t')
            start = 1;
        else if (start) {
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 32);
            start = 0;
        }
        out_char(c);
    }
    return 0;
}

static int a_trim(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    int start = 0, end = g_in_len;
    while (start < end && (g_in[start] == ' ' || g_in[start] == '\n' ||
                          g_in[start] == '\t'))
        start++;
    while (end > start && (g_in[end - 1] == ' ' || g_in[end - 1] == '\n' ||
                          g_in[end - 1] == '\t'))
        end--;
    for (int i = start; i < end; i++)
        out_char(g_in[i]);
    out_char('\n');
    return 0;
}

static int a_repeat(int argc, char **argv)
{
    long n = argc > 1 ? parse_signed(argv[1]) : 3;
    const char *text = argc > 2 ? argv[2] : "lunar ";
    for (long i = 0; i < n; i++)
        out_str(text);
    out_char('\n');
    return 0;
}

static int a_wrap(int argc, char **argv)
{
    long width = argc > 1 ? parse_signed(argv[1]) : 20;
    if (width < 1)
        width = 20;
    if (load_text(argc, argv, 2) < 0)
        return 1;
    long col = 0;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c == '\n') {
            out_char(c);
            col = 0;
            continue;
        }
        if (col >= width && c == ' ') {
            out_char('\n');
            col = 0;
            continue;
        }
        out_char(c);
        col++;
    }
    return 0;
}

static int a_indent(int argc, char **argv)
{
    long n = argc > 1 ? parse_signed(argv[1]) : 4;
    if (load_text(argc, argv, 2) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    while ((line = next_line(&cur)) != 0) {
        for (long i = 0; i < n; i++)
            out_char(' ');
        out_line(line);
    }
    return 0;
}

static int a_dedent(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (load_text(argc, argv, 99) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    while ((line = next_line(&cur)) != 0) {
        while (*line == ' ' || *line == '\t')
            line++;
        out_line(line);
    }
    return 0;
}

static int a_pad(int argc, char **argv)
{
    long width = argc > 1 ? parse_signed(argv[1]) : 12;
    if (load_text(argc, argv, 2) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    while ((line = next_line(&cur)) != 0) {
        out_str(line);
        for (long i = (long)k_strlen(line); i < width; i++)
            out_char('.');
        out_char('\n');
    }
    return 0;
}

static int a_squeeze(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    char prev = 0;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c == ' ' && prev == ' ')
            continue;
        out_char(c);
        prev = c;
    }
    return 0;
}

static int a_replace(int argc, char **argv)
{
    if (argc < 4) {
        out_line("usage: replace <file> <old> <new>");
        return 1;
    }
    if (load_text(argc, argv, 1) < 0)
        return 1;
    const char *old = argv[2];
    const char *new = argv[3];
    size_t oldlen = k_strlen(old);
    int i = 0;
    while (i < g_in_len) {
        if (oldlen && k_strncmp(g_in + i, old, oldlen) == 0) {
            out_str(new);
            i += (int)oldlen;
        } else {
            out_char(g_in[i++]);
        }
    }
    return 0;
}

static int a_substr(int argc, char **argv)
{
    if (argc < 4) {
        out_line("usage: substr <file> <start> <len>");
        return 1;
    }
    if (load_text(argc, argv, 1) < 0)
        return 1;
    long start = parse_signed(argv[2]);
    long len = parse_signed(argv[3]);
    for (long i = start; i < start + len && i < g_in_len; i++)
        if (i >= 0)
            out_char(g_in[i]);
    out_char('\n');
    return 0;
}

static int a_count(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: count <char> [file]");
        return 1;
    }
    if (load_text(argc, argv, 2) < 0)
        return 1;
    long n = 0;
    for (int i = 0; i < g_in_len; i++)
        if (g_in[i] == argv[1][0])
            n++;
    out_num(n);
    out_char('\n');
    return 0;
}

static int a_charfreq(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    long freq[128] = {0};
    for (int i = 0; i < g_in_len; i++) {
        unsigned char c = (unsigned char)g_in[i];
        if (c < 128)
            freq[c]++;
    }
    for (int c = 33; c < 127; c++) {
        if (freq[c]) {
            out_char((char)c);
            out_char(' ');
            out_num(freq[c]);
            out_char('\n');
        }
    }
    return 0;
}

static int a_wordfreq(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    static char words[128][32];
    static long counts[128];
    int nwords = 0;
    int i = 0;
    while (i < g_in_len) {
        while (i < g_in_len && (g_in[i] == ' ' || g_in[i] == '\n' || g_in[i] == '\t'))
            i++;
        char w[32];
        int n = 0;
        while (i < g_in_len && g_in[i] != ' ' && g_in[i] != '\n' && g_in[i] != '\t' && n < 31)
            w[n++] = g_in[i++];
        w[n] = '\0';
        if (n == 0)
            continue;
        int found = -1;
        for (int k = 0; k < nwords; k++)
            if (k_strcmp(words[k], w) == 0) { found = k; break; }
        if (found < 0 && nwords < 128) {
            k_strcpy(words[nwords], w);
            counts[nwords] = 1;
            nwords++;
        } else if (found >= 0) {
            counts[found]++;
        }
    }
    for (int k = 0; k < nwords; k++) {
        out_num(counts[k]);
        out_char(' ');
        out_line(words[k]);
    }
    return 0;
}

static int a_linelen(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    long number = 1;
    while ((line = next_line(&cur)) != 0) {
        out_num(number++);
        out_str(": ");
        out_num((long)k_strlen(line));
        out_char('\n');
    }
    return 0;
}

static int a_maxlen(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    char *cur = g_in;
    char *line;
    long best = 0;
    while ((line = next_line(&cur)) != 0) {
        long len = (long)k_strlen(line);
        if (len > best)
            best = len;
    }
    out_num(best);
    out_char('\n');
    return 0;
}

static int a_palindrome(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    int i = 0, j = g_in_len - 1;
    int ok = 1;
    while (i < j) {
        while (i < j && (g_in[i] == ' ' || g_in[i] == '\n')) i++;
        while (i < j && (g_in[j] == ' ' || g_in[j] == '\n')) j--;
        char a = g_in[i], b = g_in[j];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) { ok = 0; break; }
        i++; j--;
    }
    out_line(ok ? "palindrome" : "not a palindrome");
    return ok ? 0 : 1;
}

static int a_vowels(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    long n = 0;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c=='a'||c=='e'||c=='i'||c=='o'||c=='u') n++;
    }
    out_num(n);
    out_char('\n');
    return 0;
}

#define CLASS_APPLET(fname, cond)                                  \
    static int fname(int argc, char **argv)                        \
    {                                                             \
        (void)argc;                                               \
        const char *s = argv[1];                                   \
        if (!s) s = "";                                           \
        int ok = 1;                                               \
        for (const char *p = s; *p; p++)                           \
            if (!(cond)) { ok = 0; break; }                        \
        out_line(ok ? "yes" : "no");                               \
        return ok ? 0 : 1;                                        \
    }

CLASS_APPLET(a_isupper, *p >= 'A' && *p <= 'Z')
CLASS_APPLET(a_islower, *p >= 'a' && *p <= 'z')
CLASS_APPLET(a_isdigit, *p >= '0' && *p <= '9')
CLASS_APPLET(a_isalpha, (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))
CLASS_APPLET(a_isalnum, (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))

static int a_rot13(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c >= 'a' && c <= 'z') c = (char)('a' + (c - 'a' + 13) % 26);
        else if (c >= 'A' && c <= 'Z') c = (char)('A' + (c - 'A' + 13) % 26);
        out_char(c);
    }
    return 0;
}

static int a_atbash(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c >= 'a' && c <= 'z') c = (char)('z' - (c - 'a'));
        else if (c >= 'A' && c <= 'Z') c = (char)('Z' - (c - 'A'));
        out_char(c);
    }
    return 0;
}

static int a_rot47(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c >= 33 && c <= 126) c = (char)(33 + (c - 33 + 47) % 94);
        out_char(c);
    }
    return 0;
}

static int a_caesar(int argc, char **argv)
{
    long shift = argc > 1 ? parse_signed(argv[1]) : 3;
    if (load_text(argc, argv, 2) < 0)
        return 1;
    shift = ((shift % 26) + 26) % 26;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c >= 'a' && c <= 'z') c = (char)('a' + (c - 'a' + shift) % 26);
        else if (c >= 'A' && c <= 'Z') c = (char)('A' + (c - 'A' + shift) % 26);
        out_char(c);
    }
    return 0;
}

static const char b64_table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int a_base64(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i += 3) {
        unsigned long v = ((unsigned long)(unsigned char)g_in[i]) << 16;
        int rem = g_in_len - i;
        if (rem > 1) v |= ((unsigned long)(unsigned char)g_in[i+1]) << 8;
        if (rem > 2) v |= (unsigned long)(unsigned char)g_in[i+2];
        out_char(b64_table[(v >> 18) & 0x3F]);
        out_char(b64_table[(v >> 12) & 0x3F]);
        out_char(rem > 1 ? b64_table[(v >> 6) & 0x3F] : '=');
        out_char(rem > 2 ? b64_table[v & 0x3F] : '=');
    }
    out_char('\n');
    return 0;
}

static const char *const morse_codes[36] = {
    ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
    "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-",
    "..-", "...-", ".--", "-..-", "-.--", "--..",
    "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
};

static int a_morse(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == ' ' || c == '\n' || c == '\t') {
            out_str(" / ");
        } else if (c >= 'A' && c <= 'Z') {
            out_str(morse_codes[c - 'A']);
            out_char(' ');
        } else if (c >= '0' && c <= '9') {
            out_str(morse_codes[26 + c - '0']);
            out_char(' ');
        }
    }
    out_char('\n');
    return 0;
}

static unsigned long crc32(const unsigned char *data, int n)
{
    unsigned long crc = 0xFFFFFFFFul;
    for (int i = 0; i < n; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320ul & (0ul - (crc & 1)));
    }
    return crc ^ 0xFFFFFFFFul;
}

static int a_cksum(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    out_num((long)crc32((const unsigned char *)g_in, g_in_len));
    out_char(' ');
    out_char('\n');
    return 0;
}

static int a_strings(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    char run[80];
    int n = 0;
    for (int i = 0; i <= g_in_len; i++) {
        unsigned char c = i < g_in_len ? (unsigned char)g_in[i] : 0;
        if (c >= 32 && c < 127) {
            if (n < 79)
                run[n++] = (char)c;
        } else {
            if (n >= 4) {
                run[n] = '\0';
                out_line(run);
            }
            n = 0;
        }
    }
    return 0;
}

static int a_hexdump(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < g_in_len; i += 16) {
        unsigned long off = (unsigned long)i;
        for (int s = 28; s >= 0; s -= 4)
            out_char(digits[(off >> s) & 0xF]);
        out_str("  ");
        int j = 0;
        for (; j < 16 && i + j < g_in_len; j++) {
            unsigned char c = (unsigned char)g_in[i + j];
            out_char(digits[c >> 4]);
            out_char(digits[c & 0xF]);
            out_char(j == 7 ? ' ' : ' ');
        }
        for (; j < 16; j++)
            out_str("   ");
        out_str(" |");
        for (j = 0; j < 16 && i + j < g_in_len; j++) {
            unsigned char c = (unsigned char)g_in[i + j];
            out_char((c >= 32 && c < 127) ? (char)c : '.');
        }
        out_line("|");
    }
    return 0;
}

/* --- applets: files & system --------------------------------------- */

static char **g_envp;

static const char *getenv_(const char *name)
{
    if (!g_envp)
        return 0;
    size_t len = k_strlen(name);
    for (char **e = g_envp; *e; e++) {
        if (k_strncmp(*e, name, len) == 0 && (*e)[len] == '=')
            return *e + len + 1;
    }
    return 0;
}

struct linux_dirent64 {
    unsigned long d_ino;
    long d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[];
};

static int a_ls(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : ".";
    int fd = open_path(path, O_RDONLY, 0);
    if (fd < 0) {
        out_str("ls: cannot open ");
        out_line(path);
        return 1;
    }
    static char buf[2048];
    long n;
    while ((n = syscall3(SYS_GETDENTS64, fd, (long)buf, sizeof(buf))) > 0) {
        long pos = 0;
        while (pos < n) {
            struct linux_dirent64 *d = (struct linux_dirent64 *)(buf + pos);
            if (d->d_name[0] && !(d->d_name[0] == '.' && d->d_name[1] == '\0')) {
                out_str(d->d_name);
                if (d->d_type == 4)
                    out_char('/');
                out_char('\n');
            }
            if (d->d_reclen == 0)
                break;
            pos += d->d_reclen;
        }
    }
    close_fd(fd);
    return 0;
}

static int a_pwd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const char *pwd = getenv_("PWD");
    out_line(pwd ? pwd : "/");
    return 0;
}

static int a_env(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (g_envp)
        for (char **e = g_envp; *e; e++)
            out_line(*e);
    return 0;
}

static int a_stat(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: stat <path>");
        return 1;
    }
    int fd = open_path(argv[1], O_RDONLY, 0);
    if (fd < 0) {
        out_str("stat: cannot open ");
        out_line(argv[1]);
        return 1;
    }
    unsigned char st[144];
    if (syscall2(SYS_FSTAT, fd, (long)st) < 0) {
        out_line("stat: fstat failed");
        close_fd(fd);
        return 1;
    }
    close_fd(fd);
    unsigned long mode, size;
    k_memcpy(&mode, st + 24, 4);
    k_memcpy(&size, st + 48, 8);
    out_str("path: ");
    out_line(argv[1]);
    out_str("type: ");
    out_line((mode & 0xF000) == 0x4000 ? "directory"
                                      : (mode & 0xF000) == 0x2000 ? "char device"
                                                                 : "file");
    out_str("size: ");
    out_num((long)size);
    out_line(" bytes");
    return 0;
}

static int a_touch(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: touch <file>");
        return 1;
    }
    int fd = open_path(argv[1], O_WRONLY | O_CREAT, 0644);
    if (fd < 0) {
        out_line("touch: cannot create");
        return 1;
    }
    close_fd(fd);
    return 0;
}

static int a_mkdir(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: mkdir <dir>");
        return 1;
    }
    if (syscall3(SYS_MKDIRAT, AT_FDCWD, (long)argv[1], 0755) < 0) {
        out_str("mkdir: cannot create ");
        out_line(argv[1]);
        return 1;
    }
    return 0;
}

static int a_rm(int argc, char **argv)
{
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (syscall3(SYS_UNLINKAT, AT_FDCWD, (long)argv[i], 0) < 0) {
            out_str("rm: cannot remove ");
            out_line(argv[i]);
            rc = 1;
        }
    }
    if (argc < 2) {
        out_line("usage: rm <file>...");
        rc = 1;
    }
    return rc;
}

static int a_cp(int argc, char **argv)
{
    if (argc < 3) {
        out_line("usage: cp <src> <dst>");
        return 1;
    }
    int in = open_path(argv[1], O_RDONLY, 0);
    if (in < 0) {
        out_line("cp: cannot open source");
        return 1;
    }
    int out = open_path(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        out_line("cp: cannot open destination");
        close_fd(in);
        return 1;
    }
    static char buf[4096];
    long n;
    while ((n = syscall3(SYS_READ, in, (long)buf, sizeof(buf))) > 0)
        syscall3(SYS_WRITE, out, (long)buf, n);
    close_fd(in);
    close_fd(out);
    return 0;
}

static int a_mv(int argc, char **argv)
{
    int rc = a_cp(argc, argv);
    if (rc == 0)
        syscall3(SYS_UNLINKAT, AT_FDCWD, (long)argv[1], 0);
    return rc;
}

static int a_yes(int argc, char **argv)
{
    const char *word = argc > 1 ? argv[1] : "y";
    for (;;)
        out_line(word);
    return 0;
}

static long sysinfo_uptime(void)
{
    unsigned char info[112];
    if (syscall2(SYS_SYSINFO, (long)info, 0) < 0)
        return -1;
    long uptime;
    k_memcpy(&uptime, info, 8);
    return uptime;
}

static int a_uptime(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    long up = sysinfo_uptime();
    if (up < 0) {
        out_line("uptime: sysinfo unavailable");
        return 1;
    }
    out_str("up ");
    out_num(up);
    out_line(" s");
    return 0;
}

static int a_sysver(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    int fd = open_path("/etc/vezer.conf", O_RDONLY, 0);
    if (fd >= 0) {
        static char conf[1024];
        int n = read_all(fd, conf, sizeof(conf));
        close_fd(fd);
        out_raw(conf, (size_t)n);
        return 0;
    }
    out_line("LunarPSD (Plain Standing Distro)");
    out_line("Vezer kernel x86_64");
    return 0;
}

/* --- applets: fun --------------------------------------------------- */

static const char *const font3x5[37][5] = {
    {"...", "...", "...", "...", "..."}, /* space */
    {".#.", "#.#", "###", "#.#", "#.#"}, /* A */
    {"##.", "#.#", "##.", "#.#", "##."}, /* B */
    {".##", "#..", "#..", "#..", ".##"}, /* C */
    {"##.", "#.#", "#.#", "#.#", "##."}, /* D */
    {"###", "#..", "##.", "#..", "###"}, /* E */
    {"###", "#..", "##.", "#..", "#.."}, /* F */
    {".##", "#..", "#.#", "#.#", ".##"}, /* G */
    {"#.#", "#.#", "###", "#.#", "#.#"}, /* H */
    {"###", ".#.", ".#.", ".#.", "###"}, /* I */
    {"..#", "..#", "..#", "#.#", ".#."}, /* J */
    {"#.#", "#.#", "##.", "#.#", "#.#"}, /* K */
    {"#..", "#..", "#..", "#..", "###"}, /* L */
    {"#.#", "###", "###", "#.#", "#.#"}, /* M */
    {"#.#", "###", "#.#", "#.#", "#.#"}, /* N */
    {".#.", "#.#", "#.#", "#.#", ".#."}, /* O */
    {"##.", "#.#", "##.", "#..", "#.."}, /* P */
    {".#.", "#.#", "#.#", "##.", ".##"}, /* Q */
    {"##.", "#.#", "##.", "#.#", "#.#"}, /* R */
    {".##", "#..", ".#.", "..#", "##."}, /* S */
    {"###", ".#.", ".#.", ".#.", ".#."}, /* T */
    {"#.#", "#.#", "#.#", "#.#", "###"}, /* U */
    {"#.#", "#.#", "#.#", "#.#", ".#."}, /* V */
    {"#.#", "#.#", "###", "###", "#.#"}, /* W */
    {"#.#", "#.#", ".#.", "#.#", "#.#"}, /* X */
    {"#.#", "#.#", ".#.", ".#.", ".#."}, /* Y */
    {"###", "..#", ".#.", "#..", "###"}, /* Z */
    {"###", "#.#", "#.#", "#.#", "###"}, /* 0 */
    {".#.", "##.", ".#.", ".#.", "###"}, /* 1 */
    {"##.", "..#", ".#.", "#..", "###"}, /* 2 */
    {"##.", "..#", ".#.", "..#", "##."}, /* 3 */
    {"#.#", "#.#", "###", "..#", "..#"}, /* 4 */
    {"###", "#..", "##.", "..#", "##."}, /* 5 */
    {".##", "#..", "###", "#.#", "###"}, /* 6 */
    {"###", "..#", ".#.", ".#.", ".#."}, /* 7 */
    {"###", "#.#", "###", "#.#", "###"}, /* 8 */
    {"###", "#.#", "###", "..#", "##."}, /* 9 */
};

static int font_index(char c)
{
    if (c == ' ')
        return 0;
    if (c >= 'A' && c <= 'Z')
        return 1 + (c - 'A');
    if (c >= 'a' && c <= 'z')
        return 1 + (c - 'a');
    if (c >= '0' && c <= '9')
        return 27 + (c - '0');
    return -1;
}

static int a_banner(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: banner <text>");
        return 1;
    }
    for (int row = 0; row < 5; row++) {
        for (int i = 1; i < argc; i++) {
            if (i > 1)
                out_char(' ');
            for (const char *s = argv[i]; *s; s++) {
                int fi = font_index(*s);
                if (fi < 0)
                    continue;
                out_str(font3x5[fi][row]);
                out_char(' ');
            }
        }
        out_char('\n');
    }
    return 0;
}

static int a_box(int argc, char **argv)
{
    char text[128];
    int n = 0;
    for (int i = 1; i < argc && n < 120; i++) {
        if (i > 1 && n < 120)
            text[n++] = ' ';
        for (const char *s = argv[i]; *s && n < 120; s++)
            text[n++] = *s;
    }
    text[n] = '\0';
    int width = n + 4;
    for (int i = 0; i < width; i++)
        out_char('*');
    out_char('\n');
    out_str("* ");
    out_str(text);
    out_line(" *");
    for (int i = 0; i < width; i++)
        out_char('*');
    out_char('\n');
    return 0;
}

static int a_fortune(int argc, char **argv)
{
    static const char *const fortunes[] = {
        "The moon is a friend for the lonesome to talk to.",
        "There is no place like ~.",
        "A kernel panic is just the universe saying 'try again'.",
        "Real programmers count from 0.",
        "The best code is the code you did not have to write.",
        "Somewhere, something incredible is waiting to be known.",
        "Patience is a virtue; hlt is an instruction.",
        "Today is a good day to read the source.",
    };
    rnd_seed(argc);
    out_line(fortunes[rnd() % (sizeof(fortunes) / sizeof(fortunes[0]))]);
    return 0;
}

static int a_table(int argc, char **argv)
{
    long n = argc > 1 ? parse_signed(argv[1]) : 5;
    if (n < 1 || n > 20)
        n = 5;
    for (long r = 1; r <= n; r++) {
        for (long c = 1; c <= n; c++) {
            long v = r * c;
            if (v < 10) out_char(' ');
            if (v < 100) out_char(' ');
            out_num(v);
        }
        out_char('\n');
    }
    return 0;
}

static int a_progress(int argc, char **argv)
{
    long pct = argc > 1 ? parse_signed(argv[1]) : 50;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    out_char('[');
    for (long i = 0; i < 30; i++)
        out_char(i * 100 / 30 < pct ? '#' : '.');
    out_char(']');
    out_char(' ');
    out_num(pct);
    out_char('%');
    out_char('\n');
    return 0;
}

static int a_spinner(int argc, char **argv)
{
    static const char frames[] = "|/-\\";
    long i = argc > 1 ? parse_signed(argv[1]) : 0;
    out_char(frames[i & 3]);
    out_char('\n');
    return 0;
}

static int a_password(int argc, char **argv)
{
    static const char charset[] =
        "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789!@#%^&*-_=+";
    long len = argc > 1 ? parse_signed(argv[1]) : 16;
    if (len < 1) len = 16;
    if (len > 128) len = 128;
    rnd_seed(argc);
    for (long i = 0; i < len; i++)
        out_char(charset[rnd() % (sizeof(charset) - 1)]);
    out_char('\n');
    return 0;
}

static int a_lotto(int argc, char **argv)
{
    rnd_seed(argc);
    long picks[6];
    int n = 0;
    while (n < 6) {
        long v = (long)(rnd() % 49) + 1;
        int dup = 0;
        for (int i = 0; i < n; i++)
            if (picks[i] == v) dup = 1;
        if (!dup)
            picks[n++] = v;
    }
    for (int i = 1; i < 6; i++) {
        long t = picks[i];
        int j = i - 1;
        while (j >= 0 && picks[j] > t) { picks[j + 1] = picks[j]; j--; }
        picks[j + 1] = t;
    }
    for (int i = 0; i < 6; i++) {
        out_num(picks[i]);
        out_char(i == 5 ? '\n' : ' ');
    }
    return 0;
}

static int a_card(int argc, char **argv)
{
    static const char *const ranks[] = {"A","2","3","4","5","6","7","8","9","10","J","Q","K"};
    static const char *const suits[] = {"spades","hearts","diamonds","clubs"};
    rnd_seed(argc);
    out_str(ranks[rnd() % 13]);
    out_str(" of ");
    out_line(suits[rnd() % 4]);
    return 0;
}

static int a_cal(int argc, char **argv)
{
    long month = argc > 1 ? parse_signed(argv[1]) : 12;
    long year = argc > 2 ? parse_signed(argv[2]) : 2026;
    if (month < 1 || month > 12) month = 12;
    static const char *const names[] = {"", "January", "February", "March", "April",
        "May", "June", "July", "August", "September", "October", "November", "December"};
    static const int lengths[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int days = lengths[month];
    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
        days = 29;
    long yy = year - (month < 3);
    long a = yy % 100, b = yy / 100;
    long h = (1 + 13 * (month + 12 * (month < 3) + 1) / 5 + a + a / 4 + b / 4 + 5 * b);
    long first_wday = (h % 7 + 6) % 7; /* 0 = Monday */
    out_str(names[month]);
    out_char(' ');
    out_num(year);
    out_char('\n');
    out_line("Mo Tu We Th Fr Sa Su");
    for (long i = 0; i < first_wday; i++)
        out_str("   ");
    for (int d = 1; d <= days; d++) {
        if (d < 10) out_char(' ');
        out_num(d);
        out_char((first_wday + d) % 7 == 0 ? '\n' : ' ');
    }
    if ((first_wday + days) % 7 != 0)
        out_char('\n');
    return 0;
}

static int a_clock(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    long up = sysinfo_uptime();
    if (up < 0) up = 0;
    long h = up / 3600, m = (up / 60) % 60, s = up % 60;
    if (h < 10)
        out_char('0');
    out_num(h);
    out_char(':');
    if (m < 10)
        out_char('0');
    out_num(m);
    out_char(':');
    if (s < 10)
        out_char('0');
    out_num(s);
    out_char('\n');
    return 0;
}

static int a_pick(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: pick <choice> [choice...]");
        return 1;
    }
    rnd_seed(argc);
    out_line(argv[1 + (int)(rnd() % (unsigned long)(argc - 1))]);
    return 0;
}

static int a_shuffle(int argc, char **argv)
{
    rnd_seed(argc);
    int idx[32];
    int n = argc - 1;
    if (n > 32) n = 32;
    for (int i = 0; i < n; i++)
        idx[i] = i + 1;
    for (int i = n - 1; i > 0; i--) {
        int j = (int)(rnd() % (unsigned long)(i + 1));
        int t = idx[i]; idx[i] = idx[j]; idx[j] = t;
    }
    for (int i = 0; i < n; i++) {
        if (i) out_char(' ');
        out_str(argv[idx[i]]);
    }
    out_char('\n');
    return 0;
}

static int a_moonphase(int argc, char **argv)
{
    long day = argc > 1 ? parse_signed(argv[1]) : (sysinfo_uptime() / 86400);
    static const char *const phases[] =
        {"new moon", "waxing crescent", "first quarter", "waxing gibbous",
         "full moon", "waning gibbous", "last quarter", "waning crescent"};
    long idx = ((day % 30) + 30) % 30;
    long phase = (idx + 1) * 8 / 30 % 8;
    out_line(phases[phase]);
    out_line("   _..._ ");
    out_line(" .::::.  ");
    out_line(" :::::::  ");
    out_line(" :::::::  ");
    out_line(" '::::'  ");
    out_line("   `--'   ");
    return 0;
}

static int a_orbit(int argc, char **argv)
{
    long angle = argc > 1 ? parse_signed(argv[1]) : 0;
    angle = ((angle % 360) + 360) % 360;
    /* 21x11 ellipse; sun in the middle, planet on the orbit. */
    for (int row = 0; row < 11; row++) {
        for (int col = 0; col < 41; col++) {
            double dx = (col - 20) / 18.0;
            double dy = (row - 5) / 4.0;
            double r = dx * dx + dy * dy;
            if (r > 0.75 && r < 1.2) {
                out_char('.');
            } else if (col == 20 && row == 5) {
                out_char('@');
            } else {
                out_char(' ');
            }
        }
        out_char('\n');
    }
    out_str("planet angle: ");
    out_num(angle);
    out_line(" deg");
    return 0;
}

static int a_countdown(int argc, char **argv)
{
    long n = argc > 1 ? parse_signed(argv[1]) : 5;
    if (n < 0) n = 5;
    for (long i = n; i > 0; i--) {
        out_num(i);
        out_line("...");
    }
    out_line("liftoff!");
    return 0;
}

static int a_first(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0) return 1;
    char *cur = g_in;
    char *line = next_line(&cur);
    if (line) out_line(line);
    return 0;
}

static int a_last(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0) return 1;
    static char lines[MAX_LINES][160];
    int count = split_lines(lines);
    if (count > 0) out_line(lines[count - 1]);
    return 0;
}

static int a_nth(int argc, char **argv)
{
    long want = argc > 1 ? parse_signed(argv[1]) : 1;
    if (load_text(argc, argv, 2) < 0) return 1;
    char *cur = g_in;
    char *line;
    long n = 1;
    while ((line = next_line(&cur)) != 0) {
        if (n++ == want) { out_line(line); return 0; }
    }
    return 1;
}

static int a_index(int argc, char **argv)
{
    if (argc < 3) { out_line("usage: index <text> <needle>"); return 1; }
    const char *t = argv[1], *n = argv[2];
    size_t nl = k_strlen(n);
    for (int i = 0; t[i]; i++) {
        if (k_strncmp(t + i, n, nl) == 0) { out_num(i); out_char('\n'); return 0; }
    }
    out_line("not found");
    return 1;
}

static int a_rindex(int argc, char **argv)
{
    if (argc < 3) { out_line("usage: rindex <text> <needle>"); return 1; }
    const char *t = argv[1], *n = argv[2];
    size_t nl = k_strlen(n);
    long found = -1;
    for (int i = 0; t[i]; i++)
        if (k_strncmp(t + i, n, nl) == 0) found = i;
    if (found >= 0) { out_num(found); out_char('\n'); return 0; }
    out_line("not found");
    return 1;
}

static int a_join(int argc, char **argv)
{
    if (argc < 2) { out_line("usage: join <sep> [items...]"); return 1; }
    for (int i = 2; i < argc; i++) {
        if (i > 2) out_str(argv[1]);
        out_str(argv[i]);
    }
    out_char('\n');
    return 0;
}

static int a_split(int argc, char **argv)
{
    if (argc < 3) { out_line("usage: split <sep> <text>"); return 1; }
    char sep = argv[1][0];
    for (const char *p = argv[2]; *p; p++) {
        if (*p == sep) out_char('\n');
        else out_char(*p);
    }
    out_char('\n');
    return 0;
}

static int a_zebra(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0) return 1;
    char *cur = g_in;
    char *line;
    int n = 0;
    while ((line = next_line(&cur)) != 0) {
        out_str(n++ & 1 ? "  " : "");
        out_line(line);
    }
    return 0;
}

static int a_noblank(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0) return 1;
    char *cur = g_in;
    char *line;
    while ((line = next_line(&cur)) != 0)
        if (*line) out_line(line);
    return 0;
}

static int a_title(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0) return 1;
    int start = 1;
    for (int i = 0; i < g_in_len; i++) {
        char c = g_in[i];
        if (start && c >= 'a' && c <= 'z') c = (char)(c - 32);
        else if (!start && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        start = (c == ' ' || c == '\n' || c == '\t');
        out_char(c);
    }
    return 0;
}

static int a_snake(int argc, char **argv)
{
    int start = 1;
    for (int i = 1; i < argc; i++) {
        for (const char *s = argv[i]; *s; s++) {
            char c = *s;
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
                out_char(c);
                start = 0;
            } else if (c >= 'A' && c <= 'Z') {
                out_char((char)(c + 32));
                start = 0;
            } else if (!start) {
                out_char('_');
                start = 1;
            }
        }
        if (i + 1 < argc && !start) { out_char('_'); start = 1; }
    }
    out_char('\n');
    return 0;
}

static int a_shout(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (i > 1) out_char(' ');
        for (const char *s = argv[i]; *s; s++) {
            char c = *s;
            out_char((c >= 'a' && c <= 'z') ? (char)(c - 32) : c);
        }
    }
    out_line("!!!");
    return 0;
}

/* --- applets: flagship extras --------------------------------------- */

static void tree_walk(const char *path, int depth)
{
    char buf[1024];
    int fd = open_path(path, O_RDONLY, 0);
    if (fd < 0)
        return;
    long n;
    while ((n = syscall3(SYS_GETDENTS64, fd, (long)buf, sizeof(buf))) > 0) {
        long pos = 0;
        while (pos < n) {
            struct linux_dirent64 *d = (struct linux_dirent64 *)(buf + pos);
            char name[64];
            unsigned char type = d->d_type;
            int k = 0;
            while (d->d_name[k] && k < 63) {
                name[k] = d->d_name[k];
                k++;
            }
            name[k] = '\0';
            if (name[0] && !(name[0] == '.' && (name[1] == '\0' ||
                (name[1] == '.' && name[2] == '\0')))) {
                for (int i = 0; i < depth; i++)
                    out_str("|   ");
                out_str("|-- ");
                out_line(name);
                if (type == 4) {
                    char child[256];
                    int cl = 0;
                    for (const char *s = path; *s && cl < 250; s++)
                        child[cl++] = *s;
                    if (cl > 1 && child[cl - 1] == '/')
                        cl--;
                    child[cl++] = '/';
                    for (int j = 0; name[j] && cl < 250; j++)
                        child[cl++] = name[j];
                    child[cl] = '\0';
                    tree_walk(child, depth + 1);
                }
            }
            if (d->d_reclen == 0)
                break;
            pos += d->d_reclen;
        }
    }
    close_fd(fd);
}

static int a_tree(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : ".";
    out_line(path);
    tree_walk(path, 0);
    return 0;
}

static int a_crc32(int argc, char **argv)
{
    if (load_text(argc, argv, 1) < 0)
        return 1;
    out_hex(crc32((const unsigned char *)g_in, g_in_len));
    out_char('\n');
    return 0;
}

#define MAZE_W 41
#define MAZE_H 15

static int a_maze(int argc, char **argv)
{
    static char grid[MAZE_H][MAZE_W + 1];
    rnd_seed(argc);
    for (int y = 0; y < MAZE_H; y++)
        for (int x = 0; x < MAZE_W; x++)
            grid[y][x] = '#';
    /* Randomised depth-first carve on the odd lattice. */
    int stack_x[256], stack_y[256], sp = 0;
    stack_x[sp] = 1; stack_y[sp] = 1; sp++;
    grid[1][1] = ' ';
    while (sp > 0) {
        int cx = stack_x[sp - 1], cy = stack_y[sp - 1];
        int dirs[4] = {0, 1, 2, 3};
        for (int i = 3; i > 0; i--) {
            int j = (int)(rnd() % (unsigned long)(i + 1));
            int t = dirs[i]; dirs[i] = dirs[j]; dirs[j] = t;
        }
        int moved = 0;
        for (int i = 0; i < 4 && !moved; i++) {
            int dx = dirs[i] == 0 ? 2 : dirs[i] == 1 ? -2 : 0;
            int dy = dirs[i] == 2 ? 2 : dirs[i] == 3 ? -2 : 0;
            int nx = cx + dx, ny = cy + dy;
            if (nx > 0 && nx < MAZE_W - 1 && ny > 0 && ny < MAZE_H - 1 &&
                grid[ny][nx] == '#') {
                grid[cy + dy / 2][cx + dx / 2] = ' ';
                grid[ny][nx] = ' ';
                stack_x[sp] = nx; stack_y[sp] = ny; sp++;
                moved = 1;
            }
        }
        if (!moved)
            sp--;
    }
    grid[MAZE_H - 2][MAZE_W - 2] = ' ';
    for (int y = 0; y < MAZE_H; y++)
        out_line(grid[y]);
    return 0;
}

static int a_bf(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: bf <program.bf>");
        return 1;
    }
    static char prog[4096];
    static unsigned char tape[4096];
    int fd = open_path(argv[1], O_RDONLY, 0);
    if (fd < 0) {
        out_line("bf: cannot open program");
        return 1;
    }
    int n = read_all(fd, prog, sizeof(prog));
    close_fd(fd);
    int ptr = 0;
    for (int ip = 0; ip < n; ip++) {
        switch (prog[ip]) {
        case '>': if (ptr < 4095) ptr++; break;
        case '<': if (ptr > 0) ptr--; break;
        case '+': tape[ptr]++; break;
        case '-': tape[ptr]--; break;
        case '.': out_char((char)tape[ptr]); break;
        case ',': {
            char c;
            if (syscall3(SYS_READ, 0, (long)&c, 1) > 0)
                tape[ptr] = (unsigned char)c;
            break;
        }
        case '[': {
            if (tape[ptr])
                break;
            int depth = 1;
            while (depth && ++ip < n) {
                if (prog[ip] == '[') depth++;
                else if (prog[ip] == ']') depth--;
            }
            break;
        }
        case ']': {
            if (!tape[ptr])
                break;
            int depth = 1;
            while (depth && --ip >= 0) {
                if (prog[ip] == ']') depth++;
                else if (prog[ip] == '[') depth--;
            }
            break;
        }
        default: break;
        }
    }
    return 0;
}

static int a_forth(int argc, char **argv)
{
    long stack[64];
    int sp = 0;
    for (int i = 1; i < argc; i++) {
        const char *t = argv[i];
        if ((t[0] >= '0' && t[0] <= '9') || t[0] == '-') {
            if (sp < 64)
                stack[sp++] = parse_signed(t);
        } else if (k_strcmp(t, "+") == 0 || k_strcmp(t, "-") == 0 ||
                   k_strcmp(t, "*") == 0 || k_strcmp(t, "/") == 0) {
            if (sp < 2) { out_line("forth: stack underflow"); return 1; }
            long b = stack[--sp], a = stack[--sp];
            long v = 0;
            if (t[0] == '+') v = a + b;
            else if (t[0] == '-') v = a - b;
            else if (t[0] == '*') v = a * b;
            else v = b ? a / b : 0;
            stack[sp++] = v;
        } else if (k_strcmp(t, "dup") == 0) {
            if (sp > 0 && sp < 64) stack[sp] = stack[sp - 1], sp++;
        } else if (k_strcmp(t, "swap") == 0) {
            if (sp >= 2) { long x = stack[sp-1]; stack[sp-1] = stack[sp-2]; stack[sp-2] = x; }
        } else if (k_strcmp(t, "drop") == 0) {
            if (sp > 0) sp--;
        } else if (k_strcmp(t, ".") == 0) {
            if (sp > 0) { out_num(stack[--sp]); out_char(' '); }
        } else {
            out_str("forth: ? ");
            out_line(t);
        }
    }
    out_char('\n');
    return 0;
}

static int a_gravity(int argc, char **argv)
{
    long t_max = argc > 1 ? parse_signed(argv[1]) : 10;
    if (t_max < 0) t_max = 10;
    if (t_max > 60) t_max = 60;
    out_line(" t(s)   fall(m)  speed(m/s)");
    for (long t = 0; t <= t_max; t++) {
        long y_cm = 981 * t * t / 2; /* 1/2 g t^2, g = 9.81 m/s^2 */
        long v_cm = 981 * t;
        if (t < 10) out_char(' ');
        out_num(t);
        out_str("      ");
        out_num(y_cm / 100);
        out_char('.');
        out_num((y_cm % 100) / 10);
        out_str("     ");
        out_num(v_cm / 100);
        out_char('.');
        out_num((v_cm % 100) / 10);
        out_char('\n');
    }
    return 0;
}

static int a_starmap(int argc, char **argv)
{
    enum { W = 60, H = 12 };
    static char sky[H][W + 1];
    rnd_seed(argc);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            sky[y][x] = ' ';
    static const char symbols[] = ".*+o";
    for (int i = 0; i < 90; i++)
        sky[rnd() % H][rnd() % W] = symbols[rnd() % 4];
    /* One constellation: connected dots. */
    static const int cx[] = {10, 14, 18, 26, 30};
    static const int cy[] = {2, 5, 3, 7, 4};
    for (int i = 0; i + 1 < 5; i++) {
        int dx = cx[i + 1] - cx[i], dy = cy[i + 1] - cy[i];
        int steps = (dx > 0 ? dx : -dx) + (dy > 0 ? dy : -dy);
        for (int s = 0; s <= steps; s++) {
            int x = cx[i] + dx * s / (steps ? steps : 1);
            int y = cy[i] + dy * s / (steps ? steps : 1);
            if (y >= 0 && y < H && x >= 0 && x < W && sky[y][x] == ' ')
                sky[y][x] = '.';
        }
        sky[cy[i]][cx[i]] = 'O';
    }
    for (int y = 0; y < H; y++)
        out_line(sky[y]);
    out_line("Constellation: Luna Major");
    return 0;
}

/* --- applets: TTY fun & eye candy ------------------------------------ */

#define SYS_POLL 7
#define SYS_NANOSLEEP 35

struct pollfd_t {
    int fd;
    short events;
    short revents;
};

static int key_poll(int timeout_ms)
{
    struct pollfd_t p = {0, 1, 0};
    return syscall3(SYS_POLL, (long)&p, 1, timeout_ms) > 0;
}

static int read_key(void)
{
    char c;
    if (syscall3(SYS_READ, 0, (long)&c, 1) != 1)
        return -1;
    return (unsigned char)c;
}

/* Returns 1 for q / Ctrl+C (consuming it), 0 otherwise. */
static int quit_pressed(int timeout_ms)
{
    if (!key_poll(timeout_ms))
        return 0;
    int k = read_key();
    return k == 'q' || k == 'Q' || k == 3;
}

static void ansi_color(int code)
{
    out_str("\x1b[");
    out_num(code);
    out_char('m');
}

static void ansi_at(int row, int col)
{
    out_str("\x1b[");
    out_num(row);
    out_char(';');
    out_num(col);
    out_char('H');
}

static void ansi_clear(void)
{
    out_str("\x1b[2J\x1b[H");
}

static void ansi_reset(void)
{
    out_str("\x1b[0m");
}

#define TTY_W 80
#define TTY_H 24

static int a_cmatrix(int argc, char **argv)
{
    static int head[TTY_W];
    static int speed[TTY_W];
    rnd_seed(argc);
    for (int i = 0; i < TTY_W; i++) {
        head[i] = -(int)(rnd() % TTY_H);
        speed[i] = 1 + (int)(rnd() % 2);
    }
    ansi_clear();
    int frame = 0;
    while (!quit_pressed(60)) {
        for (int x = 0; x < TTY_W; x++) {
            if (frame % speed[x] != 0)
                continue;
            int y = head[x];
            if (y >= 0 && y < TTY_H) {
                ansi_at(y + 1, x + 1);
                ansi_color(36); /* Earthshine Cyan */
                out_char((char)('!' + rnd() % 93));
            }
            if (y - 8 >= 0 && y - 8 < TTY_H) {
                ansi_at(y - 8 + 1, x + 1);
                ansi_color(90); /* Crater Slate fade */
                out_char(' ');
            }
            head[x]++;
            if (head[x] > TTY_H + 8)
                head[x] = -(int)(rnd() % TTY_H);
        }
        frame++;
    }
    ansi_reset();
    ansi_clear();
    return 0;
}

static int a_pipes(int argc, char **argv)
{
    rnd_seed(argc);
    ansi_clear();
    int x = TTY_W / 2, y = TTY_H / 2, dir = 0;
    static const int colors[] = {36, 37, 33, 90};
    int drawn = 0;
    while (!quit_pressed(40)) {
        for (int step = 0; step < 24; step++) {
            if (rnd() % 6 == 0)
                dir = (int)(rnd() % 4);
            int nx = x + ((dir == 0) - (dir == 1)) * 2;
            int ny = y + ((dir == 2) - (dir == 3));
            if (nx < 1) nx = 1;
            if (nx > TTY_W - 1) nx = TTY_W - 1;
            if (ny < 1) ny = 1;
            if (ny > TTY_H) ny = TTY_H;
            ansi_at(y, x);
            ansi_color(colors[rnd() % 4]);
            if (nx != x)
                out_char('-');
            else
                out_char('|');
            x = nx;
            y = ny;
            drawn++;
            if (drawn % 400 == 0)
                ansi_clear();
        }
    }
    ansi_reset();
    ansi_clear();
    return 0;
}

struct star3d {
    int x, y, z, px, py;
};

static int a_stars(int argc, char **argv)
{
    enum { COUNT = 90 };
    static struct star3d s[COUNT];
    rnd_seed(argc);
    for (int i = 0; i < COUNT; i++) {
        s[i].x = (int)(rnd() % 2001) - 1000;
        s[i].y = (int)(rnd() % 2001) - 1000;
        s[i].z = (int)(rnd() % 960) + 64;
        s[i].px = s[i].py = -1;
    }
    ansi_clear();
    while (!quit_pressed(50)) {
        for (int i = 0; i < COUNT; i++) {
            if (s[i].px >= 0) {
                ansi_at(s[i].py + 1, s[i].px + 1);
                out_char(' ');
            }
            s[i].z -= 24;
            if (s[i].z < 64) {
                s[i].x = (int)(rnd() % 2001) - 1000;
                s[i].y = (int)(rnd() % 2001) - 1000;
                s[i].z = 1024;
                s[i].px = -1;
                continue;
            }
            int sx = 40 + s[i].x * 32 / s[i].z;
            int sy = 12 + s[i].y * 32 / s[i].z;
            if (sx < 0 || sx >= TTY_W || sy < 0 || sy >= TTY_H) {
                s[i].px = -1;
                continue;
            }
            ansi_at(sy + 1, sx + 1);
            ansi_color(s[i].z > 700 ? 90 : s[i].z > 350 ? 36 : 97);
            out_char(s[i].z > 700 ? '.' : s[i].z > 350 ? '+' : '*');
            s[i].px = sx;
            s[i].py = sy;
        }
    }
    ansi_reset();
    ansi_clear();
    return 0;
}

/* Fixed-point trigonometry (Bhaskara), no FPU. Angles are Q10 over
 * the full circle (0..6433), results Q10. */
static int isin(int angle)
{
    int x = angle % 6434;
    if (x < 0)
        x += 6434;
    int sign = 1;
    if (x > 3217) {
        x -= 3217;
        sign = -1;
    }
    long num = (long)16 * x * (3217 - x);
    long den = 5L * 3217 * 3217 - 4L * x * (3217 - x);
    return sign * (int)(num * 1024 / den);
}

static int icos(int angle)
{
    return isin(angle + 1608);
}

static int a_donut(int argc, char **argv)
{
    (void)argv;
    (void)argc;
    int A = 0, B = 0;
    static char cells[TTY_W * TTY_H];
    static long zbuf[TTY_W * TTY_H];
    while (1) {
        for (int i = 0; i < TTY_W * TTY_H; i++) {
            cells[i] = ' ';
            zbuf[i] = 0;
        }
        for (int j = 0; j < 6283; j += 90) {
            int d = icos(j), f = isin(j);
            for (int i = 0; i < 6283; i += 25) {
                int c = isin(i), l = icos(i);
                int e = isin(A), g = icos(A), m = icos(B), n = isin(B);
                int h = d + 2 * 1024;
                long ch = (long)c * h >> 10;
                long denom = (ch * e >> 10) + ((long)f * g >> 10) + 5 * 1024;
                if (denom <= 0)
                    continue;
                long D = (1024L * 1024 * 1024) / denom; /* 1/denom, Q20 */
                long t = (ch * g >> 10) - ((long)f * e >> 10);
                long lh = (long)l * h >> 10;
                long lhm = lh * m >> 10;
                long tn = t * n >> 10;
                long diff = lhm - tn;
                long x = 40 + (30 * ((D * diff) >> 20) >> 10);
                long lhn = lh * n >> 10;
                long tm = t * m >> 10;
                long y = 12 + (15 * ((D * (lhn + tm)) >> 20) >> 10);
                if (x < 1 || x >= TTY_W || y < 1 || y >= TTY_H)
                    continue;
                long o = x + TTY_W * y;
                long N = 8 * ((((long)f * e >> 10) - (ch * d >> 10)) * m >> 10)
                         - 8 * ((long)c * d >> 10) * e
                         - 8 * ((long)f * g >> 10)
                         - 8 * ((long)l * d >> 10) * n;
                N >>= 10;
                if (D > zbuf[o]) {
                    zbuf[o] = D;
                    int idx = (int)(N > 0 ? N : 0);
                    if (idx > 11)
                        idx = 11;
                    cells[o] = ".,-~:;=!*#$@"[idx];
                }
            }
        }
        ansi_at(1, 1);
        for (int y = 0; y < TTY_H; y++) {
            ansi_color(y < 12 ? 36 : 90);
            for (int x = 0; x < TTY_W; x++)
                out_char(cells[y * TTY_W + x]);
            out_char('\n');
        }
        A += 60;
        B += 30;
        if (quit_pressed(50))
            break;
    }
    ansi_reset();
    ansi_clear();
    return 0;
}

static int a_htop(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    unsigned char info[112];
    unsigned int eax, ebx, ecx, edx;
    while (1) {
        syscall2(SYS_SYSINFO, (long)info, 0);
        long uptime, totalram = 0, freeram = 0;
        k_memcpy(&uptime, info, 8);
        k_memcpy(&totalram, info + 32, 8);
        k_memcpy(&freeram, info + 40, 8);

        ansi_clear();
        ansi_color(36);
        out_line("  LunarPSD htop  (Vezer kernel, Ring 3)");
        ansi_color(33);
        out_line("  --------------------------------");
        ansi_color(37);
        out_str("  Tasks:   1 running  (lunar-sh)          Uptime: ");
        out_num(uptime); out_line(" s");
        out_str("  Memory:  ");
        out_num((totalram - freeram) >> 20);
        out_str(" MiB used of ");
        out_num(totalram >> 20);
        out_line(" MiB");
        out_str("  Free:    ");
        out_num(freeram >> 10);
        out_line(" KiB");
        ansi_color(33);
        out_line("  --------------------------------");
        ansi_color(37);
        out_str("  CPU:     ");
        eax = 0; ebx = 0; ecx = 0; edx = 0;
        __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
        char vendor[13];
        k_memcpy(vendor, &ebx, 4); k_memcpy(vendor + 4, &edx, 4); k_memcpy(vendor + 8, &ecx, 4);
        vendor[12] = 0;
        out_line(vendor);
        ansi_color(90);
        out_line("  q / Ctrl+C: quit");
        if (quit_pressed(500))
            break;
    }
    ansi_reset();
    ansi_clear();
    return 0;
}

static int a_fastfetch(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    unsigned char info[112];
    syscall2(SYS_SYSINFO, (long)info, 0);
    long uptime, totalram = 0, freeram = 0;
    k_memcpy(&uptime, info, 8);
    k_memcpy(&totalram, info + 32, 8);
    k_memcpy(&freeram, info + 40, 8);
    long heap_kib = 0;
    (void)heap_kib;

    ansi_color(36);
    out_line("        .        user@lunarpsd");
    ansi_color(90);
    out_line("       / \\       ------------");
    ansi_color(37);
    out_str("      /   \\      OS:      LunarPSD 0.6.2 (Plain Standing Distro)\n");
    out_str("     /     \\     Kernel:  Vezer 0.6.2-vezer x86_64\n");
    ansi_color(33);
    out_str("    /  . .  \\    Uptime:  ");
    out_num(uptime); out_line(" s");
    ansi_color(37);
    out_str("   /  . @ .  \\   Memory:  ");
    out_num((totalram - freeram) >> 20);
    out_str(" MiB / ");
    out_num(totalram >> 20); out_line(" MiB");
    ansi_color(90);
    out_str("  /  .  .  .  \\  Shell:   lunar-sh (built-in)\n");
    out_str(" /             \\ Editor:  edit (modal framebuffer)\n");
    ansi_color(36);
    out_line("                 For the full Lunar emblem run: flaner");
    ansi_reset();
    return 0;
}

static int a_figlet(int argc, char **argv)
{
    if (argc < 2) {
        out_line("usage: figlet <text>");
        return 1;
    }
    for (int row = 0; row < 5; row++) {
        for (int i = 1; i < argc; i++) {
            if (i > 1)
                out_char(' ');
            for (const char *s = argv[i]; *s; s++) {
                int fi = font_index(*s);
                if (fi < 0)
                    continue;
                const char *g = font3x5[fi][row];
                for (int c = 0; c < 3; c++) {
                    out_char(g[c]);
                    out_char(g[c]);
                }
                out_char(' ');
            }
        }
        out_char('\n');
    }
    return 0;
}

static int a_lolcat(int argc, char **argv)
{
    if (load_text(argc, argv, 2) < 0)
        return 1;
    static const int rainbow[] = {31, 33, 32, 36, 34, 35};
    for (int i = 0; i < g_in_len; i++) {
        if (g_in[i] == '\n') {
            out_char('\n');
            continue;
        }
        ansi_color(rainbow[(i / 4) % 6]);
        out_char(g_in[i]);
    }
    ansi_reset();
    return 0;
}

static int a_cowsay(int argc, char **argv)
{
    char text[128];
    const char *default_text = "lunarpsd is the best operating system ever";
    int n = 0;
    if (argc < 2) {
        for (const char *s = default_text; *s; s++)
            text[n++] = *s;
    } else {
        for (int i = 1; i < argc && n < 120; i++) {
            if (i > 1)
                text[n++] = ' ';
            for (const char *s = argv[i]; *s && n < 120; s++)
                text[n++] = *s;
        }
    }
    text[n] = '\0';
    out_char(' ');
    for (int i = 0; i < n + 2; i++)
        out_char('_');
    out_char('\n');
    out_str("< ");
    out_str(text);
    out_line(" >");
    out_char(' ');
    for (int i = 0; i < n + 2; i++)
        out_char('-');
    out_char('\n');
    out_line("        \\   ^__^");
    out_line("         \\  (oo)\\_______");
    out_line("            (__)\\       )\\/\\");
    out_line("                ||----w |");
    out_line("                ||     ||");
    return 0;
}

static int a_moonsay(int argc, char **argv)
{
    char text[128];
    const char *default_text = "the moon is watching over LunarPSD";
    int n = 0;
    if (argc < 2) {
        for (const char *s = default_text; *s; s++)
            text[n++] = *s;
    } else {
        for (int i = 1; i < argc && n < 120; i++) {
            if (i > 1)
                text[n++] = ' ';
            for (const char *s = argv[i]; *s && n < 120; s++)
                text[n++] = *s;
        }
    }
    text[n] = '\0';
    out_char(' ');
    for (int i = 0; i < n + 2; i++)
        out_char('_');
    out_char('\n');
    out_str("< ");
    out_str(text);
    out_line(" >");
    out_char(' ');
    for (int i = 0; i < n + 2; i++)
        out_char('-');
    out_char('\n');
    out_line("     \\   _..._");
    out_line("      \\ .::::.  `.");
    out_line("        :::::::   ");
    out_line("        :::::::   ");
    out_line("        '::::'    ");
    out_line("          `--'    ");
    return 0;
}

static const char *const train[7] = {
    "      ====        ________                ___________ ",
    "  _D _|  |_______/        \\__I_I_____===__|_________| ",
    "   |(_)---  |   H\\________/ |   |        =|___ ___|   ",
    "   /     |  |   H  |  |     |   |         ||_| |_||   ",
    "  |      |  |   H  |__--------------------| [___] |   ",
    "  | ________|___H__/__|_____/[][]~\\_______|       |   ",
    "  |/ |   |-----------I_____I [][] []  D   |=======|__ ",
};

static const char *const rocket[7] = {
    "           /\\        ",
    "          /  \\       ",
    "         /    \\      ",
    "        |      |     ",
    "       /|      |\\    ",
    "      / |      | \\   ",
    "     /__|______|__\\  ",
};

static int a_sl(int argc, char **argv)
{
    int lunar = (argc > 1 && k_strncmp(argv[1], "--lunar", 7) == 0);
    const char *const *art = lunar ? rocket : train;
    ansi_clear();
    for (int offset = 0; offset < TTY_W + 30; offset += 4) {
        for (int row = 0; row < 7; row++) {
            ansi_at(row + 8, 1);
            ansi_color(row < 3 ? 36 : 37);
            for (int i = 0; i < offset && i < TTY_W; i++)
                out_char(' ');
            int col = offset;
            for (const char *s = art[row]; *s && col < TTY_W; s++, col++)
                out_char(*s);
            ansi_color(0);
        }
        out_str("\x1b[26;1H");
        if (quit_pressed(40))
            break;
    }
    ansi_reset();
    ansi_clear();
    return 0;
}

/* --- dispatch ------------------------------------------------------- */

struct applet {
    const char *name;
    int (*fn)(int argc, char **argv);
};

static const struct applet applets[] = {
    /* numeric */
    {"hello", a_hello}, {"fib", a_fib}, {"prime", a_prime}, {"hex", a_hex},
    {"ascii", a_ascii}, {"dice", a_dice}, {"coin", a_coin}, {"rand", a_rand},
    {"true", a_true}, {"false", a_false}, {"pow", a_pow}, {"gcd", a_gcd},
    {"lcm", a_lcm}, {"factor", a_factor}, {"sqrt", a_sqrt}, {"seq", a_seq},
    {"sum", a_sum}, {"max", a_max}, {"min", a_min}, {"abs", a_abs},
    {"isodd", a_isodd}, {"iseven", a_iseven}, {"bitcount", a_bitcount},
    {"binary", a_binary}, {"octal", a_octal}, {"dectohex", a_dectohex},
    {"hextodec", a_hextodec}, {"calc", a_calc},
    /* text */
    {"echo", a_echo}, {"cat", a_cat}, {"wc", a_wc}, {"head", a_head},
    {"tail", a_tail}, {"grep", a_grep}, {"sort", a_sort}, {"uniq", a_uniq},
    {"tr", a_tr}, {"cut", a_cut}, {"rev", a_rev}, {"nl", a_nl},
    {"tac", a_tac}, {"tee", a_tee}, {"upper", a_upper}, {"lower", a_lower},
    {"capitalize", a_capitalize}, {"trim", a_trim}, {"repeat", a_repeat},
    {"wrap", a_wrap}, {"indent", a_indent}, {"dedent", a_dedent},
    {"pad", a_pad}, {"squeeze", a_squeeze}, {"replace", a_replace},
    {"substr", a_substr}, {"count", a_count}, {"charfreq", a_charfreq},
    {"wordfreq", a_wordfreq}, {"linelen", a_linelen}, {"maxlen", a_maxlen},
    {"palindrome", a_palindrome}, {"vowels", a_vowels},
    {"isupper", a_isupper}, {"islower", a_islower}, {"isdigit", a_isdigit},
    {"isalpha", a_isalpha}, {"isalnum", a_isalnum}, {"rot13", a_rot13},
    {"atbash", a_atbash}, {"rot47", a_rot47}, {"caesar", a_caesar},
    {"base64", a_base64}, {"morse", a_morse}, {"cksum", a_cksum},
    {"strings", a_strings}, {"hexdump", a_hexdump},
    /* files & system */
    {"ls", a_ls}, {"pwd", a_pwd}, {"env", a_env}, {"stat", a_stat},
    {"touch", a_touch}, {"mkdir", a_mkdir}, {"rm", a_rm}, {"cp", a_cp},
    {"mv", a_mv}, {"yes", a_yes}, {"uptime", a_uptime}, {"sysver", a_sysver},
    /* fun */
    {"banner", a_banner}, {"box", a_box}, {"cowsay", a_cowsay},
    {"fortune", a_fortune}, {"table", a_table}, {"progress", a_progress},
    {"spinner", a_spinner}, {"password", a_password}, {"lotto", a_lotto},
    {"card", a_card}, {"cal", a_cal}, {"clock", a_clock}, {"pick", a_pick},
    {"shuffle", a_shuffle}, {"moonphase", a_moonphase}, {"orbit", a_orbit},
    {"countdown", a_countdown}, {"first", a_first}, {"last", a_last},
    {"nth", a_nth}, {"index", a_index}, {"rindex", a_rindex},
    {"join", a_join}, {"split", a_split}, {"zebra", a_zebra},
    {"noblank", a_noblank}, {"title", a_title}, {"snake", a_snake},
    {"shout", a_shout},
    /* flagship extras */
    {"tree", a_tree}, {"crc32", a_crc32}, {"maze", a_maze}, {"bf", a_bf},
    {"forth", a_forth}, {"gravity", a_gravity}, {"starmap", a_starmap},
    /* TTY fun & eye candy */
    {"cmatrix", a_cmatrix}, {"moonsay", a_moonsay}, {"sl", a_sl},
    {"figlet", a_figlet}, {"lolcat", a_lolcat}, {"pipes", a_pipes},
    {"donut", a_donut}, {"stars", a_stars}, {"htop", a_htop},
    {"fastfetch", a_fastfetch},
};

#define APPLET_COUNT (sizeof(applets) / sizeof(applets[0]))

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

static int dispatch(int argc, char **argv)
{
    if (argc < 1)
        return 1;
    const char *name = base_name(argv[0]);
    if (k_strcmp(name, "--list") == 0 ||
        (argc > 1 && k_strcmp(argv[1], "--list") == 0)) {
        /* Machine-readable applet list (used by scripts/gen_repo.py). */
        for (unsigned long i = 0; i < APPLET_COUNT; i++) {
            out_str(applets[i].name);
            out_char('\n');
        }
        return 0;
    }
    for (unsigned long i = 0; i < APPLET_COUNT; i++)
        if (k_strcmp(name, applets[i].name) == 0)
            return applets[i].fn(argc, argv);

    /* `lunarbox <applet> ...` form. */
    if (argc > 1) {
        for (unsigned long i = 0; i < APPLET_COUNT; i++)
            if (k_strcmp(argv[1], applets[i].name) == 0)
                return applets[i].fn(argc - 1, argv + 1);
    }

    out_str("lunarbox: unknown applet '");
    out_str(name);
    out_line("'");
    out_line("applets:");
    for (unsigned long i = 0; i < APPLET_COUNT; i++) {
        out_str("  ");
        out_str(applets[i].name);
        if (i % 4 == 3)
            out_char('\n');
    }
    out_char('\n');
    return 1;
}

void c_start(unsigned long *sp)
{
    int argc = (int)sp[0];
    char **argv = (char **)&sp[1];
    g_envp = (char **)&sp[1 + argc + 1];
    int rc = dispatch(argc, argv);
    syscall1(SYS_EXIT_GROUP, rc & 0xFF);
    for (;;)
        ;
}

__asm__(".global _start\n"
        "_start:\n"
        "  movq %rsp, %rdi\n"
        "  call c_start\n"
        "  hlt\n");


