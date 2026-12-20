#include "process.h"
#include "shell.h"
#include "string.h"
#include "panic.h"
#include "../cpu/syscall.h"
#include "../mm/pmm.h"
#include "../mm/heap.h"

#define PAGE 4096ull
#define USER_STACK_TOP 0x7ffffff00000ull
#define USER_STACK_PAGES 16u
#define USER_MMAP_BASE 0x100000000ull /* 4 GiB, above the kernel identity map */
#define MAX_PHDRS 16

struct process *current_process;

/* Minimal ELF64 definitions (freestanding: no system headers). */
struct elf64_ehdr {
    uint8_t ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint64_t entry;
    uint64_t phoff;
    uint64_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
} __attribute__((packed));

struct elf64_phdr {
    uint32_t type;
    uint32_t flags;
    uint64_t offset;
    uint64_t vaddr;
    uint64_t paddr;
    uint64_t filesz;
    uint64_t memsz;
    uint64_t align;
} __attribute__((packed));

#define ELF_MAGIC 0x464C457Fu /* "\x7fELF" */
#define ELF_CLASS64 2
#define ELF_DATA_LSB 1
#define ELF_MACHINE_X86_64 62
#define ELF_ET_EXEC 2
#define ELF_PT_LOAD 1

static uint64_t align_up(uint64_t value, uint64_t align)
{
    return (value + align - 1) & ~(align - 1);
}

static int elf_load(struct process *proc, struct ramfs_node *file,
                    uint64_t *entry_out)
{
    if (file->size < sizeof(struct elf64_ehdr))
        return -1;
    const struct elf64_ehdr *eh = (const struct elf64_ehdr *)file->data;
    if (*(const uint32_t *)eh->ident != ELF_MAGIC ||
        eh->ident[4] != ELF_CLASS64 || eh->ident[5] != ELF_DATA_LSB ||
        eh->machine != ELF_MACHINE_X86_64 || eh->type != ELF_ET_EXEC) {
        shell_println("exec: not a static x86_64 ET_EXEC ELF");
        return -1;
    }
    if (eh->phnum == 0 || eh->phnum > MAX_PHDRS)
        return -1;
    if (eh->phoff + (uint64_t)eh->phnum * eh->phentsize > file->size)
        return -1;

    uint64_t max_end = 0;
    for (uint16_t i = 0; i < eh->phnum; i++) {
        const struct elf64_phdr *ph =
            (const struct elf64_phdr *)(file->data + eh->phoff +
                                        (uint64_t)i * eh->phentsize);
        if (ph->type != ELF_PT_LOAD || ph->memsz == 0)
            continue;
        if (ph->offset + ph->filesz > file->size)
            return -1;
        uint64_t vstart = ph->vaddr & ~(PAGE - 1);
        uint64_t vend = align_up(ph->vaddr + ph->memsz, PAGE);
        for (uint64_t v = vstart; v < vend; v += PAGE) {
            uint64_t frame;
            if (uvm_map_alloc(&proc->uvm, v, 1, &frame) != 0) {
                shell_println("exec: out of memory mapping segment");
                return -1;
            }
            /* Bytes of this page covered by the file image. */
            uint64_t page_off = v - ph->vaddr; /* may underflow for first page */
            uint64_t copy_start = 0;
            uint64_t copy_len = 0;
            if (v + PAGE > ph->vaddr && v < ph->vaddr + ph->filesz) {
                uint64_t seg_start = ph->vaddr > v ? ph->vaddr : v;
                uint64_t seg_end = ph->vaddr + ph->filesz;
                if (seg_end > v + PAGE)
                    seg_end = v + PAGE;
                copy_start = seg_start - v;
                copy_len = seg_end - seg_start;
                (void)page_off;
            }
            if (copy_len > 0) {
                const uint8_t *src = file->data + ph->offset +
                                     (v + copy_start - ph->vaddr);
                memcpy((uint8_t *)(uintptr_t)frame + copy_start, src,
                       (size_t)copy_len);
            }
            /* Everything else on the page is .bss: the frame was zeroed. */
        }
        if (ph->vaddr + ph->memsz > max_end)
            max_end = ph->vaddr + ph->memsz;
    }
    *entry_out = eh->entry;
    proc->brk_start = align_up(max_end, PAGE);
    proc->brk_current = proc->brk_start;
    return 0;
}

static void put_u64(struct process *proc, uint64_t *sp, uint64_t value)
{
    *sp -= 8;
    copy_to_user(&proc->uvm, *sp, &value, 8);
}

static void put_bytes(struct process *proc, uint64_t *sp,
                      const void *data, uint64_t len)
{
    *sp -= len;
    copy_to_user(&proc->uvm, *sp, data, (size_t)len);
}

static uint64_t put_string(struct process *proc, uint64_t *sp, const char *s)
{
    uint64_t len = strlen(s) + 1;
    put_bytes(proc, sp, s, len);
    return *sp;
}

static int setup_user_stack(struct process *proc, const char *path,
                            char *const argv[], int argc, uint64_t *rsp_out)
{
    char pwd_env[160];
    {
        const char *cwd = shell_cwd_path();
        const char *prefix = "PWD=";
        uint32_t n = 0;
        while (*prefix && n < sizeof(pwd_env) - 1)
            pwd_env[n++] = *prefix++;
        while (*cwd && n < sizeof(pwd_env) - 1)
            pwd_env[n++] = *cwd++;
        pwd_env[n] = '\0';
    }
    const char *envs[] = {"TERM=lunar", "HOME=/home", "PATH=/bin", pwd_env};
    const uint32_t env_count = 4;
    uint64_t stack_bottom = USER_STACK_TOP - USER_STACK_PAGES * PAGE;
    for (uint32_t i = 0; i < USER_STACK_PAGES; i++) {
        if (uvm_map_alloc(&proc->uvm, stack_bottom + i * PAGE, 1, NULL) != 0)
            return -1;
    }
    proc->stack_top = USER_STACK_TOP;

    uint64_t sp = USER_STACK_TOP;

    /* AT_RANDOM bytes (16). */
    uint8_t random[16];
    uint64_t seed = (uint64_t)(uintptr_t)&sp ^ (uint64_t)proc->uvm.pml4_phys;
    for (uint32_t i = 0; i < sizeof(random); i++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        random[i] = (uint8_t)(seed >> 33);
    }
    put_bytes(proc, &sp, random, sizeof(random));
    uint64_t random_ptr = sp;

    /* Strings: argv[0] is the path, followed by every extra arg. */
    uint64_t argv_ptrs[MAX_PHDRS];
    int argv_count = 0;
    argv_ptrs[argv_count++] = put_string(proc, &sp, path);
    for (int i = 0; i < argc && argv_count < MAX_PHDRS; i++)
        argv_ptrs[argv_count++] = put_string(proc, &sp, argv[i]);
    uint64_t env_ptrs[4];
    for (uint32_t i = 0; i < env_count; i++)
        env_ptrs[i] = put_string(proc, &sp, envs[i]);

    sp &= ~(uint64_t)0xF;

    /* auxv: ascending AT_PAGESZ, AT_RANDOM, AT_NULL. */
    put_u64(proc, &sp, 0);            /* AT_NULL value */
    put_u64(proc, &sp, 0);            /* AT_NULL */
    put_u64(proc, &sp, random_ptr);   /* AT_RANDOM value */
    put_u64(proc, &sp, 25);           /* AT_RANDOM */
    put_u64(proc, &sp, PAGE);         /* AT_PAGESZ value */
    put_u64(proc, &sp, 6);            /* AT_PAGESZ */

    put_u64(proc, &sp, 0);            /* envp terminator */
    for (int i = (int)env_count - 1; i >= 0; i--)
        put_u64(proc, &sp, env_ptrs[i]);

    put_u64(proc, &sp, 0);            /* argv terminator */
    for (int i = argv_count - 1; i >= 0; i--)
        put_u64(proc, &sp, argv_ptrs[i]);

    put_u64(proc, &sp, (uint64_t)argv_count); /* argc */

    *rsp_out = sp;
    return 0;
}

int user_exec(struct ramfs_node *file, const char *path,
              char *const argv[], int argc)
{
    struct process *proc = kmalloc(sizeof(*proc));
    if (!proc) {
        shell_println("exec: out of memory");
        return 1;
    }
    memset(proc, 0, sizeof(*proc));
    proc->cwd = shell_cwd();
    proc->mmap_next = USER_MMAP_BASE;

    if (uvm_space_create(&proc->uvm) != 0) {
        kfree(proc);
        shell_println("exec: could not create address space");
        return 1;
    }

    uint64_t entry;
    if (elf_load(proc, file, &entry) != 0) {
        uvm_space_destroy(&proc->uvm);
        kfree(proc);
        return 1;
    }

    uint64_t rsp;
    if (setup_user_stack(proc, path, argv, argc, &rsp) != 0) {
        uvm_space_destroy(&proc->uvm);
        kfree(proc);
        shell_println("exec: could not set up user stack");
        return 1;
    }

    proc->fds[0].used = 1; /* stdin: keyboard  */
    proc->fds[1].used = 1; /* stdout: console  */
    proc->fds[2].used = 1; /* stderr: console  */

    current_process = proc;
    user_cr3 = proc->uvm.pml4_phys;

    uint64_t code = user_enter(entry, rsp);

    user_cr3 = 0;
    current_process = NULL;
    uvm_space_destroy(&proc->uvm);
    kfree(proc);
    return (int)(code & 0xFF);
}
