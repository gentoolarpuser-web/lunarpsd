#include "cpuinfo.h"
#include "string.h"

static void cpuid(uint32_t leaf, uint32_t subleaf,
                  uint32_t *eax, uint32_t *ebx, uint32_t *ecx, uint32_t *edx)
{
    __asm__ volatile ("cpuid"
                      : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                      : "a"(leaf), "c"(subleaf));
}

void cpu_info_get(struct cpu_info *info)
{
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;

    memset(info, 0, sizeof(*info));

    cpuid(0, 0, &eax, &ebx, &ecx, &edx);
    info->max_leaf = eax;
    memcpy(info->vendor, &ebx, 4);
    memcpy(info->vendor + 4, &edx, 4);
    memcpy(info->vendor + 8, &ecx, 4);
    info->vendor[12] = '\0';

    if (info->max_leaf >= 1)
        cpuid(1, 0, &eax, &ebx, &ecx, &edx);
    info->leaf1_ecx = ecx;
    info->leaf1_edx = edx;

    cpuid(0x80000000u, 0, &eax, &ebx, &ecx, &edx);
    info->max_extended_leaf = eax;

    if (info->max_extended_leaf >= 0x80000001u) {
        cpuid(0x80000001u, 0, &eax, &ebx, &ecx, &edx);
        info->ext_edx = edx;
    }

    if (info->max_extended_leaf >= 0x80000004u) {
        for (uint32_t i = 0; i < 3; i++) {
            uint32_t regs[4];
            cpuid(0x80000002u + i, 0, &regs[0], &regs[1], &regs[2], &regs[3]);
            memcpy(info->brand + i * 16, regs, 16);
        }
        info->brand[48] = '\0';
    }
}
