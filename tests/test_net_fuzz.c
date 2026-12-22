/* A short, fixed run of the network fuzzing, so that every `make test` gives it a few seconds. `make fuzz-net` runs longer. */
#include "net_fuzz.h"
#include <time.h>

int main(void) {
    if (sec_init()) return 1;
    const clock_t t0 = clock();
    rng r = rng_seed(20261222);
    for (int i = 0; i < 4000; i++) fuzz_net_once(&r, 1);
    for (int i = 0; i < 40000; i++) fuzz_net_once(&r, 2);
    for (int i = 0; i < 6000; i++) fuzz_net_once(&r, 3);
    fuzz_net_end();
    fuzz_net_report("test_net_fuzz");
    printf("test_net_fuzz: %.2f s, %s\n", (double)(clock() - t0) / CLOCKS_PER_SEC, fz_fails ? "FAILED" : "ok");
    return fz_fails != 0;
}
