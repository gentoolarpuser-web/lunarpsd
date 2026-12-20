#pragma once
#include "../cpu/isr.h"

/* CPU exception: dump registers to serial + panic screen, halt. */
void panic_exception(struct interrupt_frame *frame) __attribute__((noreturn));

/* Plain fatal message (no register frame): same screen, halt. */
void panic(const char *message) __attribute__((noreturn));
