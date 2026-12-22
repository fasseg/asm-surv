#include "audio/tools.h"
#include <stdlib.h>

void svf_set(svf *f, float cutoff, float q, float sr) {
    const float g = tanf(PI_F * clampf(cutoff, 10, sr * 0.47f) / sr);
    f->k = 1 / q;
    f->a1 = 1 / (1 + g * (g + f->k));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}

float wander(u32 seed, float phase, int knots) {
    phase = (phase - floorf(phase)) * (float)knots;
    const int i = (int)phase % knots;
    const float f = phase - floorf(phase);
    const float a = noise_at(seed, (u32)i), b = noise_at(seed, (u32)((i + 1) % knots));
    return a + (b - a) * f * f * (3 - 2 * f);
}

float vary(track *t, float amount) { return 1 + rng_range(&t->r, -amount, amount); }

static void gains(const track *t, float pan, float amp, float g[2]) {
    if (t->ch == 1) { g[0] = amp; g[1] = 0; return; }
    const float a = (1 + clampf(pan, -1, 1)) * PI_F / 4;
    g[0] = amp * cosf(a) * 1.41421356f;
    g[1] = amp * sinf(a) * 1.41421356f;
}
static inline int put(track *t, int i, float v, const float g[2]) {
    if (i >= t->n) { if (!t->loop) return 0; i %= t->n; }
    t->x[0][i] += v * g[0];
    if (t->ch == 2) t->x[1][i] += v * g[1];
    return 1;
}
/* Factor per sample for a fall of 60 dB in `seconds` */
static float decay_rate(float seconds, float sr) { return expf(-6.9078f / maxf(seconds * sr, 1)); }
static float attack_step(float seconds, float sr) { return 1 / maxf(seconds * sr, 1); }

void add_tone(track *t, float at, float attack, float decay, float f0, float f1, float sweep, float amp, float pan) {
    float g[2], phase = 0, env = 1, up = 0, bend = 1;
    gains(t, pan, amp, g);
    const float fall = decay_rate(decay, t->sr), rise = attack_step(attack, t->sr), glide = decay_rate(maxf(sweep, 0.0005f) * 2, t->sr);
    const int start = at_time(t, at), n = at_time(t, attack + decay);
    for (int i = 0; i < n; i++) {
        up = minf(up + rise, 1);
        if (up >= 1) env *= fall;
        if (!put(t, start + i, wave_sin(phase) * env * up, g)) break;
        phase += (f1 + (f0 - f1) * bend) / t->sr;
        phase -= floorf(phase);
        bend *= glide;
    }
}

void add_fm(track *t, float at, float attack, float decay, float carrier, float ratio, float index, float index_decay, float amp, float pan) {
    float g[2], p = 0, m = 0, env = 1, up = 0;
    gains(t, pan, amp, g);
    const float fall = decay_rate(decay, t->sr), rise = attack_step(attack, t->sr), index_fall = decay_rate(index_decay, t->sr);
    const int start = at_time(t, at), n = at_time(t, attack + decay);
    index /= 2 * PI_F;
    for (int i = 0; i < n; i++) {
        up = minf(up + rise, 1);
        if (up >= 1) env *= fall;
        if (!put(t, start + i, wave_sin(p + index * wave_sin(m)) * env * up, g)) break;
        index *= index_fall;
        p += carrier / t->sr; p -= floorf(p);
        m += carrier * ratio / t->sr; m -= floorf(m);
    }
}

void add_burst(track *t, float at, float attack, float decay, pass p, float f0, float f1, float q, float amp, float pan) {
    float g[2], env = 1, up = 0;
    gains(t, pan, amp, g);
    const float fall = decay_rate(decay, t->sr), rise = attack_step(attack, t->sr);
    const int start = at_time(t, at), n = maxi(at_time(t, attack + decay), 16);
    const u32 seed = rng_u32(&t->r);
    svf f = { 0 };
    for (int i = 0; i < n; i++) {
        if (i % 16 == 0) svf_set(&f, f0 * powf(f1 / f0, (float)i / (float)n), q, t->sr);
        up = minf(up + rise, 1);
        if (up >= 1) env *= fall;
        if (!put(t, start + i, svf_pick(svf_step(&f, noise_at(seed, (u32)i)), p) * env * up, g)) break;
    }
}

void add_modes(track *t, float at, const mode *m, int count, float pitch, float amp, float damping, float pan) {
    const int start = at_time(t, at);
    for (int k = 0; k < count; k++) {
        const float w = 2 * PI_F * m[k].freq * pitch / t->sr, r = decay_rate(m[k].decay * damping, t->sr);
        if (w > PI_F * 0.9f) continue;
        float g[2], y1 = 0, y2 = -sinf(w) / r;
        gains(t, pan, amp * m[k].amp, g);
        const float a = 2 * r * cosf(w), b = -r * r;
        const int n = at_time(t, m[k].decay * damping);
        for (int i = 0; i < n; i++) {
            const float y = a * y1 + b * y2;
            if (!put(t, start + i, y1, g)) break;
            y2 = y1;
            y1 = y;
        }
    }
}

void add_click(track *t, float at, float freq, float decay, float amp, float pan) {
    const mode m = { freq, 1, decay };
    add_modes(t, at, &m, 1, 1, amp, 1, pan);
}

void add_grains(track *t, float at, float length, float per_second, float f0, float f1, float decay, float amp) {
    const int n = (int)(length * per_second);
    for (int i = 0; i < n; i++) {
        const float u = rng_f(&t->r), when = t->loop ? u : u * u; /* one-shots thin out */
        const float level = rng_f(&t->r);
        add_click(t, at + when * length, f0 * powf(f1 / f0, rng_f(&t->r)), decay * vary(t, 0.5f), amp * level * level * (t->loop ? 1 : 1 - 0.8f * when), rng_range(&t->r, -0.9f, 0.9f));
    }
}

void add_bed(track *t, pass p, float cutoff, float sweep, float q, float amp, float depth, int knots, u32 seed) {
    enum { STEP = 32 };
    const int warm = t->loop ? mini(at_time(t, 0.3f), t->n) / STEP * STEP : 0; /* filters settle before the loop starts */
    for (int c = 0; c < t->ch; c++) {
        svf f = { 0 };
        float level = 0;
        for (int at = -warm; at < t->n; at += STEP) {
            const float phase = (float)(at + STEP) / (float)t->n - 0.01f * (float)c;
            svf_set(&f, cutoff * exp2f(sweep * wander(seed, phase, knots)), q, t->sr);
            /* The level follows the same curve with some extra movement, as real gusts do */
            const float move = 0.75f * wander(seed, phase, knots) + 0.25f * wander(seed + 99, phase, knots * 5);
            const float next = amp * maxf(1 + depth * move * 1.2f, 0.02f), slope = at == -warm ? 0 : (next - level) / STEP;
            if (at == -warm) level = next;
            for (int i = at; i < at + STEP && i < t->n; i++) {
                level += slope;
                const float v = svf_pick(svf_step(&f, noise_at(seed + 7 * (u32)c + 1, (u32)((i + t->n) % t->n))), p) * level;
                if (i >= 0) t->x[c][i] += v;
            }
        }
    }
}

void add_hum(track *t, float f, int count, float slope, float odd_only, float amp, float flutter, u32 seed) {
    const float length = (float)t->n / t->sr;
    if (t->loop) f = roundf(f * length) / length;
    for (int k = 1; k <= count && f * (float)k < t->sr * 0.45f; k++) {
        const float a = amp * powf((float)k, -slope) * (k % 2 ? 1 : 1 - odd_only) * minf(1, f * (float)k / 130); /* small speakers and ears miss the lowest ones anyway */
        for (int c = 0; c < t->ch; c++) {
            const double turns = (double)f * k / t->sr;
            const float shift = noise_at(seed, (u32)k) + 0.13f * (float)c;
            float level = 0;
            for (int i = 0; i < t->n; i++) {
                if (i % 64 == 0) level = a * (1 + flutter * wander(seed + (u32)k, (float)i / (float)t->n, maxi((int)(length * 3), 2)));
                const double p = turns * i;
                t->x[c][i] += level * wave_sin((float)(p - (double)(i64)p) + shift);
            }
        }
    }
}

void add_voice(track *t, float at, const voice_def *v, float pitch, float stretch, float amp) {
    const float length = v->key[v->keys - 1].at * stretch;
    const int start = at_time(t, at), n = at_time(t, length);
    const u32 seed = rng_u32(&t->r);
    svf f[4] = { 0 }, tilt = { 0 }, air = { 0 };
    float phase = 0, rough_phase = 0, vib = 0, f0 = 0, level = 0, g[2];
    gains(t, 0, amp, g);
    const int soft = v->drive < 1;       /* a howl is nearly pure, everything else is throaty */
    svf_set(&air, 1500, 0.6f, t->sr);
    for (int i = 0; i < n; i++) {
        if (i % 16 == 0) {
            const float now = (float)i / t->sr / stretch, whole = (float)i / (float)n;
            int k = 0;
            while (k < v->keys - 2 && now >= v->key[k + 1].at) k++;
            const float u = smoothf(v->key[k].at, v->key[k + 1].at, now);
            f0 = pitch * lerpf(v->key[k].pitch, v->key[k + 1].pitch, u) * (1 + v->jitter * wander(seed, whole, maxi((int)(length * 40), 4)));
            level = lerpf(v->key[k].amp, v->key[k + 1].amp, u);
            for (int j = 0; j < 4; j++) {
                const float c = lerpf(v->formant[j], v->formant_end[j] > 0 ? v->formant_end[j] : v->formant[j], whole);
                svf_set(&f[j], c, c / (v->width * (0.6f + 0.4f * c / 1000)), t->sr);
            }
            svf_set(&tilt, soft ? maxf(f0 * 3, 500) : maxf(f0 * 7, 1100), 0.6f, t->sr);
        }
        /* Saw with a smoothed jump, softened by the tilt filter */
        const float d = f0 * (1 + v->vibrato * wave_sin(vib)) / t->sr;
        float saw = 2 * phase - 1;
        if (phase < d) { const float x = phase / d; saw -= x + x - x * x - 1; }
        else if (phase > 1 - d) { const float x = (phase - 1) / d; saw -= x * x + x + x + 1; }
        const float open = 0.35f + 0.65f * phase; /* breath pulses with the throat */
        const float air_noise = svf_step(&air, noise_at(seed, (u32)i)).band + 0.4f * noise_at(seed + 1, (u32)i);
        /* Alternate pulses differ in rough voices */
        const float gurgle = 1 - v->rough * (0.5f + 0.5f * wave_sin(rough_phase + 0.2f * wander(seed + 5, (float)i / (float)n, maxi((int)(length * 25), 4))));
        const float source = (svf_step(&tilt, saw).low * (1 - v->breath) + 1.6f * air_noise * v->breath * open) * gurgle;
        const float y = svf_step(&f[0], source).band + (soft ? 0.8f : 1.3f) * svf_step(&f[1], source).band + (soft ? 0.5f : 1.1f) * svf_step(&f[2], source).band
                        + (soft ? 0.3f : 0.8f) * svf_step(&f[3], source).band + 0.08f * source;
        const float out = tanhf(y * v->drive) / tanhf(maxf(v->drive, 0.5f)) * level;
        if (!put(t, start + i, out, g)) break;
        phase += d; phase -= floorf(phase);
        rough_phase += v->rough_hz * (1 + 0.3f * noise_at(seed + 3, (u32)i / 512)) / t->sr; rough_phase -= floorf(rough_phase);
        vib += 5.5f / t->sr; vib -= floorf(vib);
    }
}

/* Feedback delay network with eight lines and a Hadamard mix */
void echo_space(track *t, float seconds, float damping, float wet, float dry) {
    static const float times[8] = { 0.0297f, 0.0371f, 0.0411f, 0.0437f, 0.0531f, 0.0613f, 0.0677f, 0.0743f };
    enum { SIZE = 8192 };
    float (*line)[8] = calloc(SIZE, sizeof *line);
    float *out[2] = { malloc((size_t)t->n * sizeof(float)), malloc((size_t)t->n * sizeof(float)) };
    if (!line || !out[0] || !out[1]) { free(line); free(out[0]); free(out[1]); return; }
    int length[8];
    float gain[8], soft[8] = { 0 };
    for (int k = 0; k < 8; k++) {
        length[k] = (int)(times[k] * t->sr) | 1;
        gain[k] = powf(10, -3 * times[k] / seconds) * 0.35355339f;
    }
    const float keep = clampf(damping, 0, 0.95f);
    /* A loop runs once around beforehand so that its own tail is there when it starts */
    const int warm = t->loop ? mini(at_time(t, seconds), t->n) : 0;
    u32 w = 0;
    for (int i = -warm; i < t->n; i++, w++) {
        const int src = i < 0 ? i + t->n : i;
        const float in_l = t->x[0][src], in_r = t->ch == 2 ? t->x[1][src] : in_l;
        float a[8];
        for (int k = 0; k < 8; k++) {
            const float v = line[(w - (u32)length[k]) & (SIZE - 1)][k];
            soft[k] = v + (soft[k] - v) * keep;
            a[k] = soft[k] * gain[k];
        }
        if (i >= 0) { out[0][i] = (soft[0] + soft[2] - soft[4] + soft[6]) * 0.5f; out[1][i] = (soft[1] - soft[3] + soft[5] + soft[7]) * 0.5f; }
        for (int s = 1; s < 8; s *= 2) for (int k = 0; k < 8; k++) if (!(k & s)) { const float x = a[k], y = a[k + s]; a[k] = x + y; a[k + s] = x - y; }
        float *next = line[w & (SIZE - 1)];
        for (int k = 0; k < 8; k++) next[k] = a[k] + (k & 1 ? in_r : in_l) * 0.5f;
    }
    for (int i = 0; i < t->n; i++) {
        if (t->ch == 2) for (int c = 0; c < 2; c++) t->x[c][i] = t->x[c][i] * dry + out[c][i] * wet;
        else t->x[0][i] = t->x[0][i] * dry + (out[0][i] + out[1][i]) * 0.7f * wet;
    }
    free(line); free(out[0]); free(out[1]);
}

void drive_track(track *t, float amount) {
    const float norm = 1 / tanhf(amount);
    float peak = 1e-6f;
    for (int c = 0; c < t->ch; c++) for (int i = 0; i < t->n; i++) peak = maxf(peak, fabsf(t->x[c][i]));
    for (int c = 0; c < t->ch; c++) for (int i = 0; i < t->n; i++) t->x[c][i] = tanhf(t->x[c][i] / peak * amount) * norm;
}

void filter_track(track *t, pass p, float cutoff, float q) {
    const int warm = t->loop ? mini(at_time(t, 0.3f), t->n) : 0;
    for (int c = 0; c < t->ch; c++) {
        svf f = { 0 };
        svf_set(&f, cutoff, q, t->sr);
        for (int i = t->n - warm; i < t->n; i++) svf_step(&f, t->x[c][i]);
        for (int i = 0; i < t->n; i++) t->x[c][i] = svf_pick(svf_step(&f, t->x[c][i]), p);
    }
}

void fade_edges(track *t, float in, float out) {
    const int a = mini(maxi(at_time(t, in), 1), t->n), b = mini(maxi(at_time(t, out), 1), t->n);
    for (int c = 0; c < t->ch; c++) {
        for (int i = 0; i < a; i++) t->x[c][i] *= (float)i / (float)a;
        for (int i = 0; i < b; i++) t->x[c][t->n - 1 - i] *= (float)i / (float)b;
    }
}

float loudness(const track *t) {
    const int window = mini(at_time(t, 0.1f), t->n);
    float best = 0;
    for (int c = 0; c < t->ch; c++) {
        svf f = { 0 }, top = { 0 };
        svf_set(&f, 120, 0.7f, t->sr);
        svf_set(&top, 1800, 0.7f, t->sr);
        double sum = 0;
        for (int i = 0; i < t->n; i++) {
            const float v = svf_step(&f, t->x[c][i]).high, w = v + 0.6f * svf_step(&top, v).high;
            sum += w * w;
            if ((i + 1) % window == 0) { best = maxf(best, (float)(sum / window)); sum = 0; }
        }
        best = maxf(best, (float)(sum / window));
    }
    return sqrtf(best);
}
