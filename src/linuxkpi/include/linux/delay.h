#pragma once
#include <linux/types.h>

/* udelay/mdelay are calibrated busy loops (approximate); msleep
 * sleeps on the 100 Hz PIT with interrupts on. */
void udelay(unsigned long usecs);
void mdelay(unsigned long msecs);
void msleep(unsigned int msecs);
void ssleep(unsigned int seconds);
