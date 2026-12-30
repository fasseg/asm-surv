#include "app/autorun.h"

/* The simulation starts no sprint below 12: from there on only an unbroken one goes on, until nothing is left */
#define TO_START 12
#define RESTED 50

int autorun_step(autorun *a, const autorun_in *in) {
    if (in->stop) { *a = (autorun){ 0 }; return 0; }
    if (in->toggle) *a = (autorun){ .on = !a->on };
    else if (in->forward || in->back) a->on = 0;
    if (!a->on) return 0;
    if (in->pace && !in->toggle) a->walk = !a->walk;
    if (in->stamina >= RESTED) a->winded = 0;
    else if (in->stamina <= 1 || (in->stamina <= TO_START && !in->sprinting)) a->winded = 1;
    return a->walk || a->winded ? 1 : 2;
}
