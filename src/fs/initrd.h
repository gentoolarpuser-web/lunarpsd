#pragma once
#include <stdint.h>

/* Find the ustar initrd module in the Multiboot2 boot info and
 * unpack it into ramfs. Logs to serial; with no module present
 * the (empty) ramfs root is left as-is. */
void initrd_load(uint64_t mb2_info_ptr);
