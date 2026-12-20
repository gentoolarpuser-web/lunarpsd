#pragma once
#include <linux/types.h>

/* Just enough device model for the shim: drivers get an opaque
 * handle they can store data on. */
struct device {
    const char *name;
    void *driver_data;
};

static inline void *dev_get_drvdata(const struct device *dev)
{
    return dev->driver_data;
}

static inline void dev_set_drvdata(struct device *dev, void *data)
{
    dev->driver_data = data;
}
