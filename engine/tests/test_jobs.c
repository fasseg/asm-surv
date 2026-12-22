#include "check.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MAX = 20000 };
static uint32_t hits[MAX];
static uint32_t bad, grain_limit;

static void mark(void *ctx, uint64_t begin, uint64_t end, uint32_t worker) {
    if (ctx != hits || begin >= end || end - begin > grain_limit || worker > 63) __atomic_fetch_add(&bad, 1, __ATOMIC_RELAXED);
    for (uint64_t i = begin; i < end; i++) __atomic_fetch_add(&hits[i], 1, __ATOMIC_RELAXED);
}

static uint32_t in_use[64], nested_total;
static void inner(void *ctx, uint64_t begin, uint64_t end, uint32_t worker) {
    if (worker != *(uint32_t *)ctx) __atomic_fetch_add(&bad, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&nested_total, (uint32_t)(end - begin), __ATOMIC_RELAXED);
}
static void outer(void *ctx, uint64_t begin, uint64_t end, uint32_t worker) {
    (void)ctx; (void)begin; (void)end;
    if (__atomic_exchange_n(&in_use[worker], 1, __ATOMIC_ACQUIRE)) __atomic_fetch_add(&bad, 1, __ATOMIC_RELAXED);
    eng_parallel_for(inner, &worker, 100, 7);
    __atomic_store_n(&in_use[worker], 0, __ATOMIC_RELEASE);
}

static void round_trip(uint64_t count, uint64_t grain) {
    memset(hits, 0, count * sizeof *hits);
    grain_limit = (uint32_t)(count <= grain ? count : grain ? grain : 1);
    eng_parallel_for(mark, hits, count, grain);
    int once = 1;
    for (uint64_t i = 0; i < count; i++) once &= hits[i] == 1;
    if (!once) bad++;
}

void test_jobs(void) {
    round_trip(1000, 10); /* no workers yet: inline */
    grain_limit = 1000;
    bad = 0;
    round_trip(1000, 1000);
    CHECK(bad == 0);

    const uint32_t automatic = eng_jobs_init(0);
    printf("job workers: %u\n", automatic);
    CHECK(automatic >= 1 && eng_jobs_init(3) == automatic);
    eng_jobs_shutdown();
    for (int restart = 0; restart < 20; restart++) {
        eng_jobs_init(restart % 5);
        for (int i = 0; i < 2000; i++) round_trip((uint64_t)rand() % 300, (uint64_t)rand() % 20);
        for (int i = 0; i < 20; i++) round_trip(MAX, 16);
        if (restart % 4 == 0) { /* let the workers fall asleep in between */
            for (int i = 0; i < 20; i++) {
                nanosleep(&(struct timespec){ .tv_nsec = 1000000 }, 0);
                round_trip(MAX, 64);
            }
        }
        eng_jobs_shutdown();
    }
    CHECK(bad == 0);

    eng_jobs_init(0);
    for (int i = 0; i < 200; i++) {
        nested_total = 0;
        eng_parallel_for(outer, 0, 64, 1);
        if (nested_total != 6400) bad++;
    }
    CHECK(bad == 0);
    grain_limit = 10;
    CALL4(eng_parallel_for, mark, hits, 5000, 10);
    CALL(eng_jobs_init, 0, 0, 0);
    CALL(eng_jobs_shutdown, 0, 0, 0);
}
