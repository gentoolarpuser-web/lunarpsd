#pragma once
#include <linux/types.h>

/* Deferred work runs when the kernel calls lk_run_workqueue()
 * (flush_workqueue, or the shell idle loop). No SMP threads exist. */
struct work_struct {
    struct work_struct *next;
    void (*func)(struct work_struct *work);
    int pending;
};

struct workqueue_struct {
    int unused;
};

#define INIT_WORK(work, fn)          \
    do {                             \
        (work)->func = (fn);         \
        (work)->next = 0;            \
        (work)->pending = 0;         \
    } while (0)

#define DECLARE_WORK(name, fn) struct work_struct name = { 0, (fn), 0 }

bool schedule_work(struct work_struct *work);
struct workqueue_struct *create_workqueue(const char *name);
void destroy_workqueue(struct workqueue_struct *wq);
void flush_workqueue(struct workqueue_struct *wq);

/* Run every queued work item (called by flush and by the shell). */
void lk_run_workqueue(void);
