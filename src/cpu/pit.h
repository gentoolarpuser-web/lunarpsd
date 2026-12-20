#pragma once
#include <stdint.h>

/* PIT channel 0 timer. pit_init(100) gives a 100 Hz tick:
 * 100 ticks = 1 second of uptime. */
void pit_init(uint32_t frequency_hz);
uint64_t pit_ticks(void);
