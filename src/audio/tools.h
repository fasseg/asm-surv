/* Building blocks for synthesised sounds. Everything writes into a track.
 * A looping track wraps: whatever runs past the end continues at the start, so its seam is as smooth as any other point. */
#pragma once
#include "core/base.h"

typedef struct track { float *x[2]; int n, ch, loop; float sr; rng r; } track;

typedef float v8 __attribute__((vector_size(32)));

/* Sine with the phase in turns */
static inline float wave_sin(float p) {
    p -= floorf(p + 0.5f);
    const float y = p * (8 - 16 * fabsf(p));
    return y * (0.775f + 0.225f * fabsf(y));
}
static inline float noise_at(u32 seed, u32 i) { return (float)(i32)hash_u32(i + seed * 0x9e3779b9u) * 0x1p-31f; }

/* State variable filter */
typedef struct svf { float a1, a2, a3, k, s1, s2; } svf;
void svf_set(svf *f, float cutoff, float q, float sr);
typedef struct svf_out { float low, band, high; } svf_out;
static inline svf_out svf_step(svf *f, float x) {
    const float v3_ = x - f->s2, v1 = f->a1 * f->s1 + f->a2 * v3_, v2 = f->s2 + f->a2 * f->s1 + f->a3 * v3_;
    f->s1 = 2 * v1 - f->s1;
    f->s2 = 2 * v2 - f->s2;
    return (svf_out){ v2, v1 * f->k, x - f->k * v1 - v2 }; /* band has unit gain at the cutoff */
}
typedef enum pass { LOW, BAND, HIGH } pass;
static inline float svf_pick(svf_out o, pass p) { return p == LOW ? o.low : p == BAND ? o.band : o.high; }

/* Smooth random curve in -1..1 with `knots` points around a loop. phase 0..1 */
float wander(u32 seed, float phase, int knots);

float vary(track *t, float amount);                        /* 1 +- amount */
static inline int at_time(const track *t, float seconds) { return (int)(seconds * t->sr); }

/* All times in seconds, decay is the time to fall by 60 dB, pan -1..1 */
void add_tone(track *t, float at, float attack, float decay, float f0, float f1, float sweep, float amp, float pan);
void add_fm(track *t, float at, float attack, float decay, float carrier, float ratio, float index, float index_decay, float amp, float pan);
void add_burst(track *t, float at, float attack, float decay, pass p, float f0, float f1, float q, float amp, float pan);
typedef struct mode { float freq, amp, decay; } mode;
void add_modes(track *t, float at, const mode *m, int count, float pitch, float amp, float damping, float pan); /* struck object */
void add_click(track *t, float at, float freq, float decay, float amp, float pan);                 /* one grain */
void add_grains(track *t, float at, float length, float per_second, float f0, float f1, float decay, float amp); /* dense at first, then thinning */
/* Steady filtered noise for loops. The cutoff wanders by `sweep` octaves, the level by `depth` 0..1 */
void add_bed(track *t, pass p, float cutoff, float sweep, float q, float amp, float depth, int knots, u32 seed);
/* Harmonics 1..count of f with amplitudes k^-slope. For loops f is rounded to fit. */
void add_hum(track *t, float f, int count, float slope, float odd_only, float amp, float flutter, u32 seed);

/* A throat: pulses and breath through four resonances */
typedef struct voice_key { float at, pitch, amp; } voice_key;
typedef struct voice_def {
    voice_key key[7]; int keys;
    float formant[4], formant_end[4], width;               /* width: resonance bandwidth in Hz at 1 kHz */
    float breath, rough, rough_hz, jitter, vibrato, drive;
} voice_def;
void add_voice(track *t, float at, const voice_def *v, float pitch, float stretch, float amp);

void echo_space(track *t, float seconds, float damping, float wet, float dry); /* reverb, damping 0 bright..1 dull */
void drive_track(track *t, float amount);                  /* soft saturation */
void filter_track(track *t, pass p, float cutoff, float q);
void fade_edges(track *t, float in, float out);
float loudness(const track *t);                            /* loudest 100 ms, ear-weighted roughly */

void music_day(track *t); void music_night(track *t); void music_danger(track *t); void music_menu(track *t);
