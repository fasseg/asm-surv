/* The space around the listener: slapback and a dark, distant tail outdoors, a dense short room indoors. */
#pragma once
#include "audio/mix.h"

enum { ECHO_FRAMES = 1 << 15, LINE_FRAMES = 1 << 12, LINES = 8 };

typedef struct reverb {
    float echo[ECHO_FRAMES][2];
    float line[LINE_FRAMES][LINES] __attribute__((aligned(32)));
    float damp[LINES] __attribute__((aligned(32)));
    float slap[2], indoor, size;
    u32 at;
} reverb;

/* Adds the echo of the interleaved stereo block in to out. indoor and size 0..1 are smoothed here. */
void reverb_block(reverb *r, const float *in, float *out, float indoor, float size);
