#pragma once
#include <linux/types.h>

struct mutex {
    volatile int locked;
};

#define DEFINE_MUTEX(name) struct mutex name = {0};

static inline void mutex_init(struct mutex *m)
{
    m->locked = 0;
}

static inline void mutex_lock(struct mutex *m)
{
    while (__sync_lock_test_and_set(&m->locked, 1))
        while (m->locked)
            __asm__ volatile ("pause");
}

static inline void mutex_unlock(struct mutex *m)
{
    __sync_lock_release(&m->locked);
}
