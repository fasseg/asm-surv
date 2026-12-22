#include "audio/mix.h"

/* Each phase holds TAPS weights that also turn i16 into -1..1. One more phase saves a wrap. */
enum { TABLES = 6 };
static const float g_limits[TABLES] = { 1.08f, 1.35f, 1.8f, 2.6f, 4, 8 };
static float g_tables[TABLES][(PHASES + 1) * TAPS];

static double bessel(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 24; k++) { term *= x * x / (4.0 * k * k); sum += term; }
    return sum;
}

void mix_tables_init(void) {
    if (g_tables[0][TAPS / 2 - 1] != 0) return;
    for (int t = 0; t < TABLES; t++) for (int p = 0; p <= PHASES; p++) {
        const double cutoff = t ? 0.95 / (double)g_limits[t] : 0.95;
        double w[TAPS], sum = 0;
        for (int k = 0; k < TAPS; k++) {
            const double x = k - (TAPS / 2 - 1) - (double)p / PHASES, y = x / (TAPS / 2), a = 3.14159265358979 * cutoff * x;
            w[k] = (fabs(a) < 1e-9 ? 1 : sin(a) / a) * bessel(5.5 * sqrt(fmax(0, 1 - y * y)));
            sum += w[k];
        }
        for (int k = 0; k < TAPS; k++) g_tables[t][p * TAPS + k] = (float)(w[k] / sum / 32768);
    }
}

const float *mix_table(u64 step) {
    int t = 0;
    while (t < TABLES - 1 && (float)step * 0x1p-32f > g_limits[t]) t++;
    return g_tables[t];
}

static float sinc(const i16 *p, int stride, u64 pos, const float *table) {
    const float *row = table + ((u32)pos >> 24) * TAPS, t = (float)(pos & 0xffffff) * 0x1p-24f;
    float sum = 0;
    for (int k = 0; k < TAPS; k++) sum += (row[k] + (row[k + TAPS] - row[k]) * t) * p[(k - (TAPS / 2 - 1)) * stride];
    return sum;
}

void mix_ref_resample_mono(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table) {
    for (int i = 0; i < frames; i++, pos += step) dst[i] = sinc(src + (pos >> 32), 1, pos, table);
}

void mix_ref_resample_stereo(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table) {
    for (int i = 0; i < frames; i++, pos += step) {
        const i16 *p = src + 2 * (pos >> 32);
        dst[2 * i] = sinc(p, 2, pos, table);
        dst[2 * i + 1] = sinc(p + 1, 2, pos, table);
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
