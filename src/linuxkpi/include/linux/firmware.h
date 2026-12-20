#pragma once
#include <linux/types.h>
#include <linux/device.h>

struct firmware {
    size_t size;
    const u8 *data;
};

/* Load /lib/firmware/<name> from ramfs (the initrd). Returns 0 on
 * success, -ENOENT when the file is missing. */
int request_firmware(const struct firmware **fw, const char *name,
                     struct device *dev);
void release_firmware(const struct firmware *fw);
