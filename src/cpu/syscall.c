#include "syscall.h"
#include "gdt.h"
#include "../kernel/process.h"
#include "../kernel/shell.h"
#include "../kernel/string.h"
#include "../fs/ramfs.h"
#include "../cpu/pit.h"
#include "../mm/pmm.h"
#include "../drivers/keyboard.h"
#include "../drivers/serial.h"
#include "../mm/heap.h"

/* Shared with syscall.asm and isr.asm. */
uint64_t kernel_cr3;
uint64_t user_cr3;
uint64_t saved_user_rsp;
uint64_t kernel_saved_rsp;

#define MSR_EFER     0xC0000080u
#define MSR_STAR     0xC0000081u
#define MSR_LSTAR    0xC0000082u
#define MSR_SFMASK   0xC0000084u
#define MSR_FS_BASE  0xC0000100u

#define EFER_SCE (1ull << 0)

/* Masked on syscall entry: TF|IF|DF|NT|AC. */
#define SFMASK_VALUE 0x44700ull

#define AT_FDCWD (-100)
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 0x40
#define O_TRUNC 0x200

#define ENOENT 2
#define EBADF 9
#define ENOMEM 12
#define EFAULT 14
#define ENODEV 19
#define EISDIR 21
#define EINVAL 22
#define EMFILE 24
#define ENOTTY 25
#define ENOSYS 38

#define MAP_ANONYMOUS 0x20
#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1001

extern char syscall_entry[];

static uint64_t rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static void wrmsr(uint32_t msr, uint64_t value)
{
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"((uint32_t)value),
                      "d"((uint32_t)(value >> 32)));
}

void syscall_init(void)
{
    __asm__ volatile ("movq %%cr3, %0" : "=r"(kernel_cr3));

    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | EFER_SCE);
    /* SYSCALL uses STAR[47:32]: CS = that value, SS = +8.
     * SYSRET (unused; we return via iretq) uses STAR[63:48]:
     * SS = +8, CS = +16.
     * Kernel code 0x08 -> SYSCALL CS=0x08, SS=0x10 (kernel data).
     * 0x10 in the high half -> SYSRET SS=0x18 (user data),
     * CS=0x20 (user code). */
    wrmsr(MSR_STAR, ((uint64_t)GDT_KERNEL_DATA << 48) |
                    ((uint64_t)GDT_KERNEL_CODE << 32));
    wrmsr(MSR_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
    wrmsr(MSR_SFMASK, SFMASK_VALUE);
}

static uint64_t err(int e)
{
    return (uint64_t)(int64_t)-e;
}

static int fd_of(struct process *proc, uint64_t fd)
{
    return (fd < PROCESS_MAX_FDS && proc->fds[fd].used) ? (int)fd : -1;
}

/* --- console-backed fds --- */

static void console_putc(char c)
{
    char s[2] = {c, '\0'};
    shell_print(s);
}

/* Kernel-context sleep on the PIT clock (interrupts on so the timer
 * and keyboard IRQs can nest on the current stack). */
static void sleep_ms(uint64_t ms)
{
    if (ms == 0)
        return;
    uint64_t until = pit_ticks() + (ms + 9) / 10;
    __asm__ volatile ("sti");
    while (pit_ticks() < until)
        __asm__ volatile ("hlt");
    __asm__ volatile ("cli");
}

static int64_t stdin_read(struct process *proc, uint64_t buf, uint64_t count)
{
    if (count == 0)
        return 0;
    if (count == 1) {
        /* Raw single key (interactive TTY applets): no echo, no
         * line buffering. Ctrl+C arrives as the value 3. */
        __asm__ volatile ("sti");
        int key = keyboard_getkey();
        __asm__ volatile ("cli");
        char c = (char)(key & 0xFF);
        if (copy_to_user(&proc->uvm, buf, &c, 1) != 0)
            return -EFAULT;
        return 1;
    }
    if (count > 256)
        count = 256;
    char line[256];
    uint64_t n = 0;

    __asm__ volatile ("sti"); /* keyboard IRQs must arrive while we wait */
    while (n < count) {
        int key = keyboard_getkey();
        if (key == '\n' || key == '\r') {
            console_putc('\n');
            break;
        }
        if (key == '\b' || key == 127) {
            if (n > 0) {
                n--;
                shell_print("\b \b");
            }
            continue;
        }
        if (key >= 32 && key < 127) {
            line[n++] = (char)key;
            console_putc((char)key);
        }
    }
    __asm__ volatile ("cli");

    if (copy_to_user(&proc->uvm, buf, line, (size_t)n) != 0)
        return -EFAULT;
    return (int64_t)n;
}

static int64_t stdout_write(struct process *proc, uint64_t buf, uint64_t count)
{
    char chunk[128];
    uint64_t done = 0;
    while (done < count) {
        uint64_t n = count - done;
        if (n > sizeof(chunk))
            n = sizeof(chunk);
        if (copy_from_user(&proc->uvm, chunk, buf + done, (size_t)n) != 0)
            return -EFAULT;
        shell_print_bytes(chunk, (size_t)n);
        done += n;
    }
    return (int64_t)count;
}

/* --- syscalls --- */

static uint64_t sys_read(struct process *proc, uint64_t fd, uint64_t buf,
                        uint64_t count)
{
    if (fd == 0)
        return (uint64_t)stdin_read(proc, buf, count);
    int f = fd_of(proc, fd);
    if (f < 3)
        return err(EBADF);
    struct process_fd *entry = &proc->fds[f];
    if (!entry->node)
        return err(EBADF);
    uint64_t avail = entry->node->size > entry->offset
                         ? entry->node->size - entry->offset : 0;
    uint64_t n = count < avail ? count : avail;
    if (n > 0 && copy_to_user(&proc->uvm, buf,
                             entry->node->data + entry->offset,
                             (size_t)n) != 0)
        return err(EFAULT);
    entry->offset += n;
    return n;
}

static uint64_t sys_write(struct process *proc, uint64_t fd, uint64_t buf,
                          uint64_t count)
{
    if (fd == 1 || fd == 2)
        return (uint64_t)stdout_write(proc, buf, count);
    int f = fd_of(proc, fd);
    if (f < 3)
        return err(EBADF);
    struct process_fd *entry = &proc->fds[f];
    if (!entry->node || !entry->writable)
        return err(EBADF);
    if (count > (1u << 20))
        return err(ENOMEM);

    uint8_t *chunk = kmalloc((size_t)(count ? count : 1));
    if (!chunk)
        return err(ENOMEM);
    if (copy_from_user(&proc->uvm, chunk, buf, (size_t)count) != 0) {
        kfree(chunk);
        return err(EFAULT);
    }
    int rc = ramfs_write_at(entry->node, entry->offset, chunk, count);
    kfree(chunk);
    if (rc != RAMFS_OK)
        return err(ENOMEM);
    entry->offset += count;
    return count;
}

static uint64_t sys_writev(struct process *proc, uint64_t fd, uint64_t iov,
                           uint64_t iovcnt)
{
    struct { uint64_t base; uint64_t len; } vec[16];
    if (iovcnt > 16)
        iovcnt = 16;
    if (iovcnt > 0 &&
        copy_from_user(&proc->uvm, vec, iov, (size_t)iovcnt * sizeof(vec[0])) != 0)
        return err(EFAULT);
    uint64_t total = 0;
    for (uint64_t i = 0; i < iovcnt; i++) {
        uint64_t r = sys_write(proc, fd, vec[i].base, vec[i].len);
        if ((int64_t)r < 0)
            return total > 0 ? total : r;
        total += r;
    }
    return total;
}

static uint64_t sys_close(struct process *proc, uint64_t fd)
{
    if (fd < 3)
        return 0;
    int f = fd_of(proc, fd);
    if (f < 0)
        return err(EBADF);
    memset(&proc->fds[f], 0, sizeof(proc->fds[f]));
    return 0;
}

static void put_u64_at(uint8_t *buf, uint32_t offset, uint64_t value)
{
    memcpy(buf + offset, &value, 8);
}

static void put_u32_at(uint8_t *buf, uint32_t offset, uint32_t value)
{
    memcpy(buf + offset, &value, 4);
}

static uint64_t sys_fstat(struct process *proc, uint64_t fd, uint64_t statbuf)
{
    uint8_t st[144];
    memset(st, 0, sizeof(st));

    if (fd <= 2) {
        put_u64_at(st, 16, 1);              /* st_nlink */
        put_u32_at(st, 24, 0x21B6);         /* S_IFCHR | 0666 */
        put_u64_at(st, 56, 1024);           /* st_blksize */
        put_u64_at(st, 0, 0x500);           /* st_dev */
        put_u64_at(st, 40, 0x500);          /* st_rdev */
    } else {
        int f = fd_of(proc, fd);
        if (f < 0 || !proc->fds[f].node)
            return err(EBADF);
        struct ramfs_node *node = proc->fds[f].node;
        put_u64_at(st, 0, 0x500);           /* st_dev */
        put_u64_at(st, 8, (uint64_t)(uintptr_t)node); /* st_ino */
        put_u64_at(st, 16, 1);              /* st_nlink */
        put_u32_at(st, 24, 0x81A4);         /* S_IFREG | 0644 */
        put_u64_at(st, 48, node->size);     /* st_size */
        put_u64_at(st, 56, 1024);           /* st_blksize */
        put_u64_at(st, 64, (node->size + 511) / 512); /* st_blocks */
    }
    if (copy_to_user(&proc->uvm, statbuf, st, sizeof(st)) != 0)
        return err(EFAULT);
    return 0;
}

static uint64_t sys_mmap(struct process *proc, uint64_t addr, uint64_t len,
                         uint64_t prot, uint64_t flags, uint64_t fd,
                         uint64_t offset)
{
    (void)prot;
    (void)offset;
    if (!(flags & MAP_ANONYMOUS) || (int64_t)fd >= 0)
        return err(ENODEV);
    if (len == 0)
        return err(EINVAL);
    uint64_t pages = (len + 4095) / 4096;
    if (pages > 1024)
        return err(ENOMEM);

    uint64_t base;
    if (addr != 0) {
        if ((addr & 0xFFF) != 0)
            return err(EINVAL);
        base = addr;
    } else {
        base = proc->mmap_next;
        proc->mmap_next += pages * 4096;
    }
    for (uint64_t i = 0; i < pages; i++) {
        if (uvm_map_alloc(&proc->uvm, base + i * 4096, 1, NULL) != 0)
            return err(ENOMEM);
    }
    return base;
}

static uint64_t sys_brk(struct process *proc, uint64_t addr)
{
    if (addr == 0)
        return proc->brk_current;
    if (addr < proc->brk_start || addr > proc->brk_start + (64u << 20))
        return proc->brk_current;
    uint64_t target = (addr + 4095) & ~4095ull;
    while (proc->brk_current < target) {
        if (uvm_translate(&proc->uvm, proc->brk_current, 0) == 0) {
            if (uvm_map_alloc(&proc->uvm, proc->brk_current, 1, NULL) != 0)
                return proc->brk_current;
        }
        proc->brk_current += 4096;
    }
    return proc->brk_current;
}

static uint64_t sys_arch_prctl(struct process *proc, uint64_t code,
                              uint64_t addr)
{
    if (code == ARCH_SET_FS) {
        wrmsr(MSR_FS_BASE, addr);
        proc->fs_base = addr;
        return 0;
    }
    if (code == ARCH_GET_FS)
        return copy_to_user(&proc->uvm, addr, &proc->fs_base, 8) == 0
                   ? 0 : err(EFAULT);
    return err(EINVAL);
}

struct pollfd_user {
    int fd;
    short events;
    short revents;
};

#define POLLIN 0x0001

static uint64_t sys_poll(struct process *proc, uint64_t fds_ptr,
                         uint64_t nfds, uint64_t timeout_ms)
{
    if (nfds > 16)
        return err(EINVAL);
    struct pollfd_user fds[16];
    if (nfds > 0 &&
        copy_from_user(&proc->uvm, fds, fds_ptr, (size_t)nfds * sizeof(fds[0])) != 0)
        return err(EFAULT);

    int64_t timeout = (int64_t)timeout_ms;
    uint64_t deadline = timeout > 0 ? pit_ticks() + ((uint64_t)timeout + 9) / 10 : 0;
    int ready = 0;
    __asm__ volatile ("sti");
    for (;;) {
        ready = 0;
        for (uint64_t i = 0; i < nfds; i++) {
            fds[i].revents = 0;
            if (fds[i].fd == 0 && keyboard_pending()) {
                fds[i].revents = POLLIN;
                ready++;
            } else if (fds[i].fd >= 3 && fd_of(proc, (uint64_t)fds[i].fd) >= 0) {
                fds[i].revents = POLLIN; /* files are always ready */
                ready++;
            }
        }
        if (ready || timeout == 0 || (timeout > 0 && pit_ticks() >= deadline))
            break;
        __asm__ volatile ("hlt");
    }
    __asm__ volatile ("cli");

    if (nfds > 0 &&
        copy_to_user(&proc->uvm, fds_ptr, fds, (size_t)nfds * sizeof(fds[0])) != 0)
        return err(EFAULT);
    return (uint64_t)ready;
}

static uint64_t sys_nanosleep(struct process *proc, uint64_t req_ptr, uint64_t rem_ptr)
{
    (void)rem_ptr;
    int64_t ts[2] = {0, 0}; /* { seconds, nanoseconds } */
    if (copy_from_user(&proc->uvm, ts, req_ptr, sizeof(ts)) != 0)
        return err(EFAULT);
    if (ts[0] < 0 || ts[1] < 0)
        return err(EINVAL);
    uint64_t ms = (uint64_t)ts[0] * 1000u + (uint64_t)ts[1] / 1000000u;
    if (ms > 60000)
        ms = 60000;
    sleep_ms(ms);
    return 0;
}

static uint64_t sys_sysinfo(struct process *proc, uint64_t info_ptr)
{
    uint8_t info[112];
    memset(info, 0, sizeof(info));
    uint64_t uptime = pit_ticks() / 100;
    memcpy(info + 0, &uptime, 8);                    /* uptime (s) */
    uint64_t total = pmm_usable_frame_count() * 4096ull;
    uint64_t free_mem = pmm_free_frame_count() * 4096ull;
    memcpy(info + 32, &total, 8);                    /* totalram */
    memcpy(info + 40, &free_mem, 8);                 /* freeram */
    uint16_t procs = 1;
    memcpy(info + 80, &procs, 2);                    /* procs */
    uint32_t mem_unit = 1;
    memcpy(info + 104, &mem_unit, 4);                /* mem_unit */
    if (copy_to_user(&proc->uvm, info_ptr, info, sizeof(info)) != 0)
        return err(EFAULT);
    return 0;
}

/* linux_dirent64 layout: ino(8) off(8) reclen(2) type(1) name[] */
static uint32_t dirent_write(uint8_t *buf, uint32_t pos, uint64_t ino,
                             uint8_t type, const char *name)
{
    uint64_t name_len = strlen(name) + 1;
    uint16_t reclen = (uint16_t)((19 + name_len + 7) & ~7ull);
    memcpy(buf + pos, &ino, 8);
    int64_t off = (int64_t)(pos + reclen);
    memcpy(buf + pos + 8, &off, 8);
    memcpy(buf + pos + 16, &reclen, 2);
    buf[pos + 18] = type;
    memcpy(buf + pos + 19, name, (size_t)name_len);
    return reclen;
}

static uint64_t sys_getdents64(struct process *proc, uint64_t fd,
                               uint64_t buf, uint64_t count)
{
    int f = fd_of(proc, fd);
    if (f < 0 || !proc->fds[f].node || !ramfs_is_dir(proc->fds[f].node))
        return err(EBADF);
    if (count > 2048)
        count = 2048;

    struct process_fd *entry = &proc->fds[f];
    uint8_t out[2048];
    uint32_t pos = 0;

    /* Synthetic "." and ".." entries occupy offsets 0 and 1. */
    if (entry->offset == 0)
        pos += dirent_write(out, pos, 1, 4, ".");
    if (entry->offset <= 1)
        pos += dirent_write(out, pos, 1, 4, "..");

    uint32_t child_index = entry->offset > 1 ? (uint32_t)(entry->offset - 2) : 0;
    uint32_t seen = 0;
    for (struct ramfs_node *child = entry->node->first_child; child;
         child = child->next_sibling) {
        if (seen++ < child_index)
            continue;
        uint16_t reclen = (uint16_t)((19 + strlen(child->name) + 1 + 7) & ~7ull);
        if (pos + reclen > count)
            break;
        pos += dirent_write(out, pos, (uint64_t)(uintptr_t)child,
                            ramfs_is_dir(child) ? 4 : 8, child->name);
        child_index++;
    }
    entry->offset = (uint64_t)child_index + 2;

    if (pos > 0 && copy_to_user(&proc->uvm, buf, out, pos) != 0)
        return err(EFAULT);
    return pos;
}

static uint64_t sys_mkdirat(struct process *proc, uint64_t dirfd,
                            uint64_t pathname, uint64_t mode)
{
    (void)dirfd;
    (void)mode;
    char path[256];
    if (copy_cstr_from_user(&proc->uvm, path, pathname, sizeof(path)) != 0)
        return err(EFAULT);
    int rc = ramfs_mkdir(proc->cwd, path);
    if (rc == RAMFS_EEXIST)
        return err(17); /* EEXIST */
    if (rc == RAMFS_ENOTDIR)
        return err(20); /* ENOTDIR */
    if (rc == RAMFS_ENOENT)
        return err(ENOENT);
    return rc == RAMFS_OK ? 0 : err(ENOMEM);
}

static uint64_t sys_unlinkat(struct process *proc, uint64_t dirfd,
                             uint64_t pathname, uint64_t flags)
{
    (void)dirfd;
    char path[256];
    if (copy_cstr_from_user(&proc->uvm, path, pathname, sizeof(path)) != 0)
        return err(EFAULT);
    struct ramfs_node *node = ramfs_resolve(proc->cwd, path);
    if (!node)
        return err(ENOENT);
    if (ramfs_is_dir(node) && !(flags & 0x200))
        return err(EISDIR);
    int rc = ramfs_delete(proc->cwd, path);
    if (rc == RAMFS_ENOTEMPTY)
        return err(39); /* ENOTEMPTY */
    return rc == RAMFS_OK ? 0 : err(ENOENT);
}

static uint64_t sys_openat(struct process *proc, uint64_t dirfd,
                           uint64_t pathname, uint64_t flags, uint64_t mode)
{
    (void)dirfd;
    (void)mode;
    char path[256];
    if (copy_cstr_from_user(&proc->uvm, path, pathname, sizeof(path)) != 0)
        return err(EFAULT);

    struct ramfs_node *node = ramfs_resolve(proc->cwd, path);
    if (!node) {
        if (!(flags & O_CREAT))
            return err(ENOENT);
        int rc = ramfs_create_file(proc->cwd, path, &node);
        if (rc != RAMFS_OK)
            return err(rc == RAMFS_ENOMEM ? ENOMEM : ENOENT);
    }
    if (ramfs_is_dir(node) && (flags & (O_WRONLY | O_RDWR)))
        return err(EISDIR);

    int slot = -1;
    for (int i = 3; i < PROCESS_MAX_FDS; i++) {
        if (!proc->fds[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return err(EMFILE);

    proc->fds[slot].used = 1;
    proc->fds[slot].node = node;
    proc->fds[slot].offset = 0;
    proc->fds[slot].writable = (flags & (O_WRONLY | O_RDWR)) != 0;
    if (flags & O_TRUNC)
        node->size = 0;
    return (uint64_t)slot;
}

uint64_t syscall_dispatch(uint64_t num, uint64_t a1, uint64_t a2,
                          uint64_t a3, uint64_t a4, uint64_t a5,
                          uint64_t a6)
{
    struct process *proc = current_process;
    if (!proc)
        user_exit(1); /* Ring-3 syscall without a process: kill it */


    switch (num) {
    case 0:   return sys_read(proc, a1, a2, a3);
    case 1:   return sys_write(proc, a1, a2, a3);
    case 3:   return sys_close(proc, a1);
    case 5:   return sys_fstat(proc, a1, a2);
    case 7:   return sys_poll(proc, a1, a2, a3);
    case 9:   return sys_mmap(proc, a1, a2, a3, a4, a5, a6);
    case 10:  return 0; /* mprotect: everything is already user RW */
    case 11:  return 0; /* munmap: frames are reclaimed at exit       */
    case 12:  return sys_brk(proc, a1);
    case 13:  return 0; /* rt_sigaction: no signals in 0.5.0          */
    case 14:  return 0; /* rt_sigprocmask */
    case 16:  return err(ENOTTY);
    case 20:  return sys_writev(proc, a1, a2, a3);
    case 24:  return 0; /* sched_yield */
    case 35:  return sys_nanosleep(proc, a1, a2);
    case 99:  return sys_sysinfo(proc, a1);
    case 39:  return 1; /* getpid */
    case 102: case 104: case 107: case 108: case 110: return 0; /* uid/gid/pid */
    case 158: return sys_arch_prctl(proc, a1, a2);
    case 186: return 1; /* gettid */
    case 217: return sys_getdents64(proc, a1, a2, a3);
    case 218: return 1; /* set_tid_address */
    case 231: user_exit(a1 & 0xFF); /* exit_group: never returns */
    case 257: return sys_openat(proc, a1, a2, a3, a4);
    case 258: return sys_mkdirat(proc, a1, a2, a3);
    case 263: return sys_unlinkat(proc, a1, a2, a3);
    case 273: return 0; /* set_robust_list */
    case 302: return 0; /* prlimit64 */
    case 334: return err(ENOSYS); /* rseq: musl falls back cleanly */
    default:  return err(ENOSYS);
    }
}
