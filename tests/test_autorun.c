/* Running on by itself: what starts and ends it, breath, walking instead. */
#include "app/autorun.h"
#include <stdio.h>

static int failed;
#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); failed++; } } while (0)
#define BREATH(left, ...) autorun_step(&a, &(autorun_in){ .stamina = left __VA_OPT__(,) __VA_ARGS__ })
#define STEP(...) BREATH(100 __VA_OPT__(,) __VA_ARGS__)

int main(void) {
    autorun a = { 0 };
    CHECK(STEP() == 0);
    CHECK(STEP(.pace = 1) == 0 && !a.walk);                       /* Shift alone is no order */
    CHECK(STEP(.toggle = 1) == 2 && STEP() == 2);
    CHECK(STEP(.toggle = 1) == 0 && STEP() == 0);
    /* Each of the ways out, and it stays out */
    STEP(.toggle = 1); CHECK(STEP(.forward = 1) == 0 && STEP() == 0);
    STEP(.toggle = 1); CHECK(STEP(.back = 1) == 0 && STEP() == 0);
    STEP(.toggle = 1); CHECK(STEP(.stop = 1) == 0 && STEP() == 0);
    CHECK(STEP(.toggle = 1, .stop = 1) == 0 && !a.on);            /* not in deep water */
    CHECK(STEP(.toggle = 1, .forward = 1) == 2);                  /* T while W goes down: T is meant */
    /* Shift, there and back; a new start runs */
    CHECK(STEP(.pace = 1) == 1 && STEP() == 1 && STEP(.pace = 1) == 2);
    STEP(.pace = 1); STEP(.toggle = 1); CHECK(STEP(.toggle = 1) == 2);
    CHECK(STEP(.toggle = 1) == 0 && STEP(.toggle = 1, .pace = 1) == 2);
    /* Out of breath: walks until half of it is back */
    CHECK(BREATH(5, .sprinting = 1) == 2);
    CHECK(BREATH(0.6f, .sprinting = 1) == 1);
    CHECK(BREATH(20) == 1 && BREATH(49) == 1 && BREATH(50) == 2);
    CHECK(BREATH(20) == 2);                              /* 20 is enough to begin with */
    CHECK(BREATH(10) == 1);                              /* the simulation would not let him sprint */
    CHECK(BREATH(30, .pace = 1) == 1 && BREATH(60) == 1 && STEP(.pace = 1) == 2);
    printf(failed ? "%d checks failed\n" : "autorun: all good\n", failed);
    return failed != 0;
}
