#pragma once
#include <linux/types.h>
#include <linux/irqflags.h>

/* Single-CPU kernel: a flag with interrupt masking is a correct
 * mutual exclusion primitive (no spinning across CPUs exists). */
typedef struct {
    volatile int locked;
} spinlock_t;

#define DEFINE_SPINLOCK(name) spinlock_t name = {0};

static inline void spin_lock_init(spinlock_t *lock)
{
    lock->locked = 0;
}

static inline void spin_lock(spinlock_t *lock)
{
    while (__sync_lock_test_and_set(&lock->locked, 1))
        while (lock->locked)
            __asm__ volatile ("pause");
}

static inline void spin_unlock(spinlock_t *lock)
{
    __sync_lock_release(&lock->locked);
}

static inline unsigned long spin_lock_irqsave(spinlock_t *lock)
{
    unsigned long flags = lk_irq_save();
    spin_lock(lock);
    return flags;
}

static inline void spin_unlock_irqrestore(spinlock_t *lock, unsigned long flags)
{
    spin_unlock(lock);
    lk_irq_restore(flags);
}

static inline void spin_lock_irq(spinlock_t *lock)
{
    local_irq_disable();
    spin_lock(lock);
}

static inline void spin_unlock_irq(spinlock_t *lock)
{
    spin_unlock(lock);
    local_irq_enable();
}
