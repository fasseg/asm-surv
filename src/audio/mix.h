/* Mix kernels: AVX2 in mix.asm, mix_ref_* is the plain C version the test compares against. */
#pragma once
#include "core/base.h"

enum { MIX_BLOCK = 256, GUARD_BEFORE = 16, GUARD_AFTER = 64, TAPS = 16, PHASES = 256 }; /* frames readable around a sound's data */

/* A sound ready to play. data points GUARD_BEFORE frames into mem; the guards hold silence, or the other end of a loop. */
typedef struct sound_data {
    i16 *mem;
    const i16 *data;
    u32 frames, rate;
    u8 channels, loop;
    float gain;
} sound_data;

/* Windowed-sinc resampling. pos and step are 32.32 fixed point frames, src is read from 7 frames before to 8 after each
 * position. table comes from mix_table(step), which also holds the highs back when a sound plays faster than it was recorded. */
const float *mix_table(u64 step);
void mix_tables_init(void);
void mix_resample_mono(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table);
void mix_resample_stereo(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table);
/* One pole per channel, in place */
void mix_lowpass(float *buf, int frames, int channels, float coeff, float state[2]);
/* Adds to interleaved stereo. gain = left, right, and their change per frame. frames is a multiple of eight. */
void mix_add_mono(float *out, const float *in, int frames, const float gain[4]);
void mix_add_stereo(float *out, const float *in, int frames, const float gain[4]);

void mix_ref_resample_mono(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table);
void mix_ref_resample_stereo(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table);
void mix_ref_lowpass(float *buf, int frames, int channels, float coeff, float state[2]);
void mix_ref_add_mono(float *out, const float *in, int frames, const float gain[4]);
void mix_ref_add_stereo(float *out, const float *in, int frames, const float gain[4]);
