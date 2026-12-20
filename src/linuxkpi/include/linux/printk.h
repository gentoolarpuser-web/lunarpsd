#pragma once
#include <linux/types.h>

void lk_printk(const char *fmt, ...);

#define pr_info(...) lk_printk(__VA_ARGS__)
#define pr_err(...) lk_printk(__VA_ARGS__)
#define pr_warn(...) lk_printk(__VA_ARGS__)
#define pr_debug(...) lk_printk(__VA_ARGS__)
#define pr_notice(...) lk_printk(__VA_ARGS__)
#define dev_info(dev, ...) lk_printk(__VA_ARGS__)
#define dev_err(dev, ...) lk_printk(__VA_ARGS__)
#define dev_warn(dev, ...) lk_printk(__VA_ARGS__)
#define dev_dbg(dev, ...) lk_printk(__VA_ARGS__)
#define WARN_ON(cond) (!!(cond))
#define BUG_ON(cond) ((void)(cond))
