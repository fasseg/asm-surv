#ifndef CHECK_H
#define CHECK_H
#include "engine.h"
#include <stdio.h>

extern int checks, failures;
/* Runs fn and returns 0 if callee-saved registers and rsp survived */
extern int abi_check(void *fn, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t *result);

#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CALL(fn, a, b, c) CALL4(fn, a, b, c, 0)
#define CALL4(fn, a, b, c, d) ({ uint64_t r_; CHECK(abi_check((void *)(fn), (uint64_t)(a), (uint64_t)(b), (uint64_t)(c), (uint64_t)(d), &r_) == 0); r_; })
#endif
