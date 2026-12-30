/* Running on without a hand on the keys. No engine, no simulation: main.c says what is pressed and how the body is. */
#pragma once

typedef struct autorun { int on, walk, winded; } autorun;           /* walk: chosen with Shift. winded: until there is breath again */
typedef struct autorun_in {
    int toggle, forward, back, pace;       /* pressed in this frame: T, W, S, Shift */
    int stop;                              /* whatever else ends it: E, sitting down, sleep, death, deep water, the window lost the keyboard */
    int sprinting; float stamina;          /* as the simulation has them, stamina 0..100 */
} autorun_in;
int autorun_step(autorun *a, const autorun_in *in);                  /* once a frame. 0 stand, 1 walk, 2 run */
