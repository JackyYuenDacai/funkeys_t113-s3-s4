#ifndef WB_FORMULA_H
#define WB_FORMULA_H
#include <stdbool.h>
struct signals {
    int tick, index, random, input, music, hour, battery, page;
};
/* Bounded postfix integer expression. No jumps, system calls or memory access. */
bool formula(const char *code, const struct signals *env, int *result);
#endif
