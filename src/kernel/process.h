#pragma once
#include <stdint.h>
#include "../mm/vmm.h"
#include "../fs/ramfs.h"

#define PROCESS_MAX_FDS 16

struct process_fd {
    int used;
    struct ramfs_node *node; /* NULL for stdio */
    uint64_t offset;
    int writable;
};

struct process {
    struct uvm_space uvm;
    struct ramfs_node *cwd;
    uint64_t brk_start;
    uint64_t brk_current;
    uint64_t mmap_next;
    uint64_t stack_top;
    uint64_t fs_base;
    struct process_fd fds[PROCESS_MAX_FDS];
};

extern struct process *current_process;

/* Load `file` (an ELF64 static executable), set up the Ring-3 stack
 * with argv/envp/auxv, run it until exit_group or a fatal exception,
 * then reclaim its address space. Returns the exit code. */
int user_exec(struct ramfs_node *file, const char *path,
              char *const argv[], int argc);
