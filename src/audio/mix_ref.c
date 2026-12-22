#include "audio/mix.h"

static float cubic(const i16 *p, int stride, float t) {
    const float a = p[-stride], b = p[0], c = p[stride], d = p[2 * stride];
    const float c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2 * c - 0.5f * d, c3 = 0.5f * (d - a) + 1.5f * (b - c);
    return (((c3 * t + c2) * t + c1) * t + b) * 0x1p-15f;
}

void mix_ref_resample_mono(float *dst, const i16 *src, u64 pos, u64 step, int frames) {
    for (int i = 0; i < frames; i++, pos += step) dst[i] = cubic(src + (pos >> 32), 1, (float)((u32)pos >> 8) * 0x1p-24f);
}

void mix_ref_resample_stereo(float *dst, const i16 *src, u64 pos, u64 step, int frames) {
    for (int i = 0; i < frames; i++, pos += step) {
        const i16 *p = src + 2 * (pos >> 32);
        const float t = (float)((u32)pos >> 8) * 0x1p-24f;
        dst[2 * i] = cubic(p, 2, t);
        dst[2 * i + 1] = cubic(p + 1, 2, t);
    }
}

void mix_ref_lowpass(float *buf, int frames, int channels, float coeff, float state[2]) {
    for (int i = 0; i < frames; i++) for (int c = 0; c < channels; c++) {
        state[c] += coeff * (*buf - state[c]);
        *buf++ = state[c];
    }
}

void mix_ref_add_mono(float *out, const float *in, int frames, const float gain[4]) {
    for (int i = 0; i < frames; i++) {
        out[2 * i] += in[i] * (gain[0] + gain[2] * (float)i);
        out[2 * i + 1] += in[i] * (gain[1] + gain[3] * (float)i);
    }
}

void mix_ref_add_stereo(float *out, const float *in, int frames, const float gain[4]) {
    for (int i = 0; i < frames; i++) {
        out[2 * i] += in[2 * i] * (gain[0] + gain[2] * (float)i);
        out[2 * i + 1] += in[2 * i + 1] * (gain[1] + gain[3] * (float)i);
    }
}
