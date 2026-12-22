/* Slow ambient pieces: detuned pads, a felt piano and a long reverb. Loops wrap, so chords ring across the seam. */
#include "audio/tools.h"

static float note(int midi) { return 440 * exp2f((float)(midi - 69) / 12); }

/* Four sets of eight partials, two per ear, slightly out of tune with each other */
static void pad(track *t, float at, float attack, float hold, float release, float freq, float amp, float slope, float pan) {
    v8 now[4], before[4], turn[4];
    const float right = sinf((1 + pan) * PI_F / 4), left = cosf((1 + pan) * PI_F / 4);
    const int deep = freq < 135;        /* beating between low notes sounds like a fault */
    float shared[8];
    for (int k = 0; k < 8; k++) shared[k] = rng_f(&t->r);
    amp *= sqrtf(minf(1, freq / 180));
    for (int s = 0; s < 4; s++) {
        const float detune = exp2f(rng_range(&t->r, 1.5f, 5) * (s & 1 ? 1 : -1) * (deep ? 0.08f : 1) / 1200);
        for (int k = 0; k < 8; k++) {
            const float f = freq * detune * (float)(k + 1) * (1 + rng_range(&t->r, -0.0006f, 0.0006f)), w = 2 * PI_F * f / t->sr;
            const float a = f > t->sr * 0.4f ? 0 : amp * powf((float)(k + 1), -slope) * (s < 2 ? left : right), phase = (deep ? shared[k] + 0.03f * (float)s : rng_f(&t->r)) * 2 * PI_F;
            now[s][k] = a * sinf(phase);
            before[s][k] = a * sinf(phase - w);
            turn[s][k] = 2 * cosf(w);
        }
    }
    const int start = at_time(t, at), n = at_time(t, attack + hold + release);
    const float up = attack * t->sr, down = release * t->sr, end = (float)n;
    for (int i = 0; i < n; i++) {
        const float x = minf(minf((float)i / up, (end - (float)i) / down), 1), env = x * x * (3 - 2 * x);
        const v8 l = now[0] + now[1], r = now[2] + now[3];
        const int j = (start + i) % t->n;
        t->x[0][j] += env * (l[0] + l[1] + l[2] + l[3] + l[4] + l[5] + l[6] + l[7]);
        t->x[1][j] += env * (r[0] + r[1] + r[2] + r[3] + r[4] + r[5] + r[6] + r[7]);
        for (int s = 0; s < 4; s++) { const v8 next = turn[s] * now[s] - before[s]; before[s] = now[s]; now[s] = next; }
    }
}

static void piano(track *t, float at, int midi, float amp, float pan) {
    mode m[9];
    const float f = note(midi), length = clampf(9 - (float)(midi - 40) * 0.09f, 3, 9);
    for (int k = 0; k < 9; k++) {
        const float h = (float)(k + 1);
        m[k] = (mode){ f * h * sqrtf(1 + 0.0004f * h * h), powf(h, -1.7f) * (k == 6 ? 0.3f : 1), length / (1 + 0.55f * (float)k) };
    }
    add_modes(t, at, m, 9, 1, amp, 1, pan);
    add_modes(t, at + 0.0015f, m, 4, 1.0009f, amp * 0.5f, 0.8f, -pan); /* second string */
    add_burst(t, at, 0.003f, 0.05f, LOW, 500, 200, 0.7f, amp * 0.5f, pan); /* felt */
}

static void glass(track *t, float at, int midi, float amp, float pan) {
    add_fm(t, at, 0.02f, 5, note(midi), 3.01f, 0.5f, 1.2f, amp, pan);
    add_tone(t, at, 0.05f, 4, note(midi) * 2.004f, note(midi) * 2.004f, 0.01f, amp * 0.25f, -pan);
}

typedef struct chord { int notes[6]; } chord; /* midi, 0 ends the list */

static void chords(track *t, const chord *c, int count, float amp, float slope) {
    const float bar = (float)t->n / t->sr / (float)count;
    for (int i = 0; i < count; i++) for (int k = 0; k < 6 && c[i].notes[k]; k++) {
        const float late = 0.35f * (float)k * rng_f(&t->r);
        pad(t, bar * (float)i + late, bar * 0.35f, bar * 0.4f, bar * 0.5f, note(c[i].notes[k]), amp * (k ? 0.7f : 0.9f), slope, k ? (k % 2 ? 0.5f : -0.5f) : 0);
    }
}

typedef struct tone { float beat; int midi; float amp; } tone;

void music_day(track *t) {
    static const chord c[] = { { { 38, 45, 53, 60, 64 } }, { { 34, 41, 50, 57, 60 } }, { { 41, 48, 57, 64, 67 } }, { { 36, 43, 52, 62, 67 } } };
    static const tone line[] = { { 3, 69, 1 }, { 5, 72, 0.7f }, { 9, 64, 0.8f }, { 18, 65, 0.9f }, { 20.5f, 69, 0.6f }, { 24, 62, 0.8f }, { 33, 76, 0.8f }, { 34.5f, 72, 0.6f }, { 39, 67, 0.9f }, { 48, 74, 0.7f }, { 50, 67, 0.7f }, { 54, 64, 0.8f }, { 57.5f, 62, 0.6f } };
    chords(t, c, 4, 0.05f, 1.9f);
    for (size_t i = 0; i < COUNT(line); i++) piano(t, line[i].beat + rng_range(&t->r, 0, 0.15f), line[i].midi, 0.2f * line[i].amp, rng_range(&t->r, -0.4f, 0.4f));
    add_bed(t, BAND, 700, 0.6f, 0.8f, 0.02f, 0.7f, 6, 301);
    echo_space(t, 5.5f, 0.35f, 0.55f, 0.75f);
}

void music_night(track *t) {
    static const chord c[] = { { { 33, 45, 52, 59, 60 } }, { { 29, 41, 48, 55, 57 } }, { { 38, 45, 50, 57, 64 } }, { { 28, 40, 47, 54, 57 } } };
    static const tone line[] = { { 6, 76, 0.8f }, { 13, 83, 0.4f }, { 21, 72, 0.7f }, { 23.5f, 79, 0.4f }, { 36, 74, 0.7f }, { 41, 81, 0.35f }, { 51, 71, 0.8f }, { 53, 78, 0.4f } };
    chords(t, c, 4, 0.05f, 2.1f);
    for (size_t i = 0; i < COUNT(line); i++) glass(t, line[i].beat, line[i].midi, 0.1f * line[i].amp, rng_range(&t->r, -0.7f, 0.7f));
    piano(t, 9.5f, 57, 0.1f, -0.2f); piano(t, 28, 53, 0.1f, 0.2f); piano(t, 44.5f, 50, 0.11f, -0.1f);
    add_bed(t, LOW, 160, 0.5f, 0.9f, 0.09f, 0.7f, 5, 311);
    echo_space(t, 7, 0.45f, 0.65f, 0.65f);
}

void music_danger(track *t) {
    const float length = (float)t->n / t->sr, beat = length / 48; /* 90 bpm */
    static const chord c[] = { { { 28, 40, 47, 53 } }, { { 28, 40, 46, 52 } } };
    static const u8 low[] = { 40, 40, 41, 40, 40, 46, 41, 40 };
    chords(t, c, 2, 0.06f, 1.4f);
    for (int i = 0; i < 48; i++) {
        const float at = beat * (float)i;
        if (i % 4 == 0 || i % 8 == 3) { add_tone(t, at, 0.003f, 0.6f, 120, 52, 0.04f, i % 8 == 0 ? 0.36f : 0.22f, 0); add_burst(t, at, 0.002f, 0.12f, LOW, 900, 200, 0.7f, 0.25f, 0); }
        if (i % 16 == 14) for (int k = 0; k < 3; k++) add_tone(t, at + beat * (float)k / 1.5f, 0.003f, 0.5f, 170 - 25 * (float)k, 75 - 9 * (float)k, 0.04f, 0.25f, 0.4f - 0.4f * (float)k);
        for (int half = 0; half < 2; half++) { /* restless low strings */
            const float f = note(low[(2 * i + half) % 8]), a = (half ? 0.09f : 0.13f) * (0.7f + 0.3f * wander(321, (float)i / 48, 6));
            for (int k = 1; k < 9; k++) add_tone(t, at + beat * 0.5f * (float)half, 0.012f, 0.4f, f * (float)k, f * (float)k, 0.01f, a / powf((float)k, 0.8f), k % 2 ? 0.3f : -0.3f);
        }
    }
    for (int i = 0; i < 4; i++) { /* rising dissonance into each phrase */
        const float at = length / 4 * (float)i + length * 0.12f;
        pad(t, at, 3.6f, 0.3f, 0.8f, note(i % 2 ? 65 : 64), 0.022f, 1.1f, -0.6f);
        pad(t, at, 3.6f, 0.3f, 0.8f, note(i % 2 ? 70 : 65), 0.022f, 1.1f, 0.6f);
    }
    add_bed(t, LOW, 210, 0.5f, 1, 0.12f, 0.6f, 8, 322);
    echo_space(t, 2.8f, 0.45f, 0.3f, 0.9f);
}

void music_menu(track *t) {
    static const chord c[] = { { { 33, 45, 52, 59, 64 } }, { { 29, 41, 48, 57, 64 } }, { { 36, 43, 52, 59, 62 } }, { { 28, 40, 47, 55, 62 } } };
    /* The same falling figure over each chord, answered differently */
    static const tone line[] = { { 1, 76, 1 }, { 2.75f, 72, 0.7f }, { 4.5f, 71, 0.8f }, { 8, 69, 0.9f }, { 15, 76, 0.9f }, { 16.75f, 72, 0.7f }, { 18.5f, 69, 0.8f }, { 22, 67, 0.7f },
                                 { 29, 74, 1 }, { 30.75f, 71, 0.7f }, { 32.5f, 67, 0.8f }, { 36, 64, 0.8f }, { 38, 67, 0.5f }, { 43, 71, 0.9f }, { 44.75f, 67, 0.6f }, { 46.5f, 66, 0.7f }, { 50, 64, 0.9f } };
    static const tone bass[] = { { 0, 45, 1 }, { 7, 52, 0.6f }, { 14, 41, 1 }, { 21, 48, 0.6f }, { 28, 48, 1 }, { 35, 43, 0.7f }, { 42, 40, 1 }, { 49, 47, 0.6f } };
    chords(t, c, 4, 0.05f, 1.8f);
    for (size_t i = 0; i < COUNT(line); i++) piano(t, line[i].beat + rng_range(&t->r, 0, 0.06f), line[i].midi, 0.19f * line[i].amp, rng_range(&t->r, -0.3f, 0.3f));
    for (size_t i = 0; i < COUNT(bass); i++) piano(t, bass[i].beat, bass[i].midi, 0.09f * bass[i].amp, 0);
    add_bed(t, BAND, 480, 0.6f, 0.8f, 0.03f, 0.7f, 6, 331);
    echo_space(t, 5, 0.35f, 0.5f, 0.8f);
}
