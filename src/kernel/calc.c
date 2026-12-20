#include "calc.h"
#include <stddef.h>

struct parser {
    const char *p;
    const char *error;
};

static void skip_ws(struct parser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t')
        ps->p++;
}

static int peek(struct parser *ps)
{
    skip_ws(ps);
    return *ps->p;
}

static int64_t parse_expr(struct parser *ps);

static int64_t parse_number(struct parser *ps)
{
    skip_ws(ps);
    const char *start = ps->p;
    int base = 10;
    if (start[0] == '0' && (start[1] == 'x' || start[1] == 'X')) {
        base = 16;
        ps->p += 2;
    }
    uint64_t value = 0;
    int digits = 0;
    for (;;) {
        char c = *ps->p;
        int d;
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f')
            d = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F')
            d = c - 'A' + 10;
        else
            break;
        value = value * (uint64_t)base + (uint64_t)d;
        digits++;
        ps->p++;
    }
    if (digits == 0) {
        ps->error = "expected a number";
        return 0;
    }
    return (int64_t)value;
}

static int64_t parse_primary(struct parser *ps)
{
    if (peek(ps) == '(') {
        ps->p++;
        int64_t value = parse_expr(ps);
        if (ps->error)
            return 0;
        if (peek(ps) != ')') {
            ps->error = "expected ')'";
            return 0;
        }
        ps->p++;
        return value;
    }
    return parse_number(ps);
}

static int64_t parse_unary(struct parser *ps)
{
    if (peek(ps) == '-') {
        ps->p++;
        return -parse_unary(ps);
    }
    if (peek(ps) == '+') {
        ps->p++;
        return parse_unary(ps);
    }
    return parse_primary(ps);
}

static int64_t parse_term(struct parser *ps)
{
    int64_t value = parse_unary(ps);
    for (;;) {
        int op = peek(ps);
        if (op != '*' && op != '/' && op != '%')
            return value;
        ps->p++;
        int64_t rhs = parse_unary(ps);
        if (ps->error)
            return 0;
        if ((op == '/' || op == '%') && rhs == 0) {
            ps->error = "division by zero";
            return 0;
        }
        if (op == '*')
            value *= rhs;
        else if (op == '/')
            value /= rhs;
        else
            value %= rhs;
    }
}

static int64_t parse_expr(struct parser *ps)
{
    int64_t value = parse_term(ps);
    for (;;) {
        int op = peek(ps);
        if (op != '+' && op != '-')
            return value;
        ps->p++;
        int64_t rhs = parse_term(ps);
        if (ps->error)
            return 0;
        value = (op == '+') ? value + rhs : value - rhs;
    }
}

int calc_eval(const char *expr, int64_t *result, const char **error)
{
    struct parser ps = {expr, NULL};
    int64_t value = parse_expr(&ps);
    if (!ps.error) {
        skip_ws(&ps);
        if (*ps.p != '\0')
            ps.error = "unexpected trailing characters";
    }
    if (ps.error) {
        if (error)
            *error = ps.error;
        return -1;
    }
    *result = value;
    return 0;
}
