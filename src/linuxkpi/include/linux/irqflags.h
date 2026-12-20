#pragma once
#include <linux/types.h>

static inline unsigned long lk_irq_save(void)
{
    unsigned long flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void lk_irq_restore(unsigned long flags)
{
    __asm__ volatile ("pushq %0; popfq" : : "r"(flags) : "memory", "cc");
}

static inline void local_irq_disable(void)
{
    __asm__ volatile ("cli" : : : "memory");
}

static inline void local_irq_enable(void)
{
    __asm__ volatile ("sti" : : : "memory");
}

#define local_irq_save(flags) ((flags) = lk_irq_save())
#define local_irq_restore(flags) lk_irq_restore(flags)
