/* make fuzz-net FUZZ_TIME=600 [FUZZ_SEED=n]: damaged input for all layers of the network code, for as long as asked.
 * Prints its seed; the same seed repeats the same run. */
#include "net_fuzz.h"
#include <time.h>

int main(int argc, char **argv) {
    const double seconds = argc > 1 ? atof(argv[1]) : 60;
    const u64 seed = argc > 2 && atoll(argv[2]) ? (u64)atoll(argv[2]) : (u64)time(0);
    struct timespec t0, t;
    if (sec_init()) return 1;
    printf("fuzz_net: %.0f s, seed %llu\n", seconds, (unsigned long long)seed);
    rng r = rng_seed(seed);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    double last = 0;
    while (!fz_fails) {
        /* in turns, so that every layer gets its share of the time whatever a round of it costs */
        static const int rounds[4] = { 50, 20, 200, 30 };
        for (int which = 0; which < 4; which++) for (int i = 0; i < rounds[which]; i++) fuzz_net_once(&r, which);
        clock_gettime(CLOCK_MONOTONIC, &t);
        const double passed = (double)(t.tv_sec - t0.tv_sec) + (double)(t.tv_nsec - t0.tv_nsec) * 1e-9;
        if (passed - last >= 30) { last = passed; printf("fuzz_net: %.0f s ", passed); fuzz_net_report("so far"); fflush(stdout); }
        if (passed >= seconds) break;
    }
    fuzz_net_end();
    fuzz_net_report("fuzz_net");
    printf("fuzz_net: seed %llu, %s\n", (unsigned long long)seed, fz_fails ? "FAILED" : "ok");
    return fz_fails != 0;
}
