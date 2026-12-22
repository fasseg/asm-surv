/* Built-in sounds, computed at start-up. */
#pragma once
#include "audio/mix.h"

typedef struct synth_info { const char *name; int variants; } synth_info;
int synth_count(void);
synth_info synth_get(int index);
/* out[k] belongs to the k-th variant counted over all sounds. Skips sounds with skip[index] set. Uses several threads. 0 or -1. */
int synth_all(sound_data *out, const u8 *skip);

/* Converts interleaved floats to a playable sound. level multiplies on playback. 0 or -1. */
int sound_pack(sound_data *out, const float *samples, u32 frames, int channels, u32 rate, int loop, float level);
int sound_load_wav(sound_data *out, const char *path, int loop); /* PCM16 or float32, mono or stereo. -1 if unusable */
