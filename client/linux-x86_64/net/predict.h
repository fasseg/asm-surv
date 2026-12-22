/* The player's own body, moved at once by the same code the server runs (player_tick, so phys_capsule_move), and set
 * right when the server's word arrives: back to what the server had after input `ack`, the inputs since replayed,
 * and the difference to what was shown faded out over a few frames instead of jumped. */
#pragma once
#include "net/proto.h"

enum { PREDICT_INPUTS = 128 };      /* two seconds of inputs not yet confirmed */

typedef struct predict {
    sim_input in[PREDICT_INPUTS];   /* by seq */
    u32 seq, acked;
    vec3 truth, offset;             /* the sim shows truth + offset */
    u8 started;
    /* how good it is */
    u64 steps, corrections, snaps;  /* snaps: differences too large to fade */
    double error_sum; float error_max;
} predict;

void predict_step(predict *p, sim *s, u32 me, const sim_input *in);                          /* a new input: remembered, and carried out now */
void predict_correct(predict *p, sim *s, u32 me, const proto_self *self, u32 ack);           /* the server's state after input ack */
