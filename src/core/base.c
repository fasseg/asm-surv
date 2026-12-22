#include "core/base.h"
#include <stdio.h>
#include <stdlib.h>

static void (*g_sink)(const char *);

void log_sink(void (*sink)(const char *line)) { g_sink = sink; }

void log_msg(const char *fmt, ...) {
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s\n", line);
    if (g_sink) g_sink(line);
}

void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("fatal: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

u64 hash_bytes(const void *data, size_t size, u64 seed) {
    const u8 *p = data;
    u64 h = seed ^ 0xcbf29ce484222325ull;
    for (; size >= 8; size -= 8, p += 8) {
        u64 w;
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9fb21c651e98df25ull;
        h ^= h >> 32;
    }
    while (size--) h = (h ^ *p++) * 0x100000001b3ull;
    return h ^ h >> 29;
}
