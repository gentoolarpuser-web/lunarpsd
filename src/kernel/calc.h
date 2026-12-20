#pragma once
#include <stdint.h>

/* Evaluate an integer expression: decimal or 0x hex literals,
 * + - * / % and parentheses, unary minus. Returns 0 and sets
 * *result on success, or -1 with *error pointing at a message. */
int calc_eval(const char *expr, int64_t *result, const char **error);
