#pragma once
#include <stdint.h>

struct cpu_info {
    uint32_t max_leaf;
    uint32_t max_extended_leaf;
    char vendor[13];
    char brand[49];
    uint32_t leaf1_ecx;
    uint32_t leaf1_edx;
    uint32_t ext_edx; /* leaf 0x80000001 */
};

void cpu_info_get(struct cpu_info *info);
