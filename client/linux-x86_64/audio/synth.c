#include "audio/synth.h"
#include "audio/tools.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <unistd.h>

#define R(lo, hi) rng_range(&t->r, lo, hi)
#define MODES(...) (const mode[]){ __VA_ARGS__ }, (int)COUNT(((const mode[]){ __VA_ARGS__ }))

enum { SAND, DIRT, GRASS, ROCK, SNOW, MUD, METAL, WOOD, WATER, FLESH, STONE };

/* --- steps and impacts --- */

static void wood_knock(track *t, float at, float pitch, float amp) {
    add_modes(t, at, MODES({ 172, 1, 0.16f }, { 318, 0.7f, 0.12f }, { 545, 0.5f, 0.08f }, { 910, 0.32f, 0.05f }, { 1480, 0.2f, 0.03f }, { 2350, 0.1f, 0.02f }), pitch * vary(t, 0.04f), amp, vary(t, 0.15f), 0);
}
static void stone_knock(track *t, float at, float pitch, float amp) {
    add_modes(t, at, MODES({ 640, 0.5f, 0.05f }, { 1370, 0.8f, 0.06f }, { 2280, 0.8f, 0.05f }, { 3420, 0.5f, 0.04f }, { 5150, 0.3f, 0.025f }), pitch * vary(t, 0.06f), amp, vary(t, 0.2f), 0);
}
static void metal_ring(track *t, float at, float pitch, float amp, float ring) {
    add_modes(t, at, MODES({ 311, 0.45f, 0.5f }, { 742, 0.8f, 0.6f }, { 1187, 0.6f, 0.5f }, { 1893, 0.6f, 0.4f }, { 2741, 0.45f, 0.3f }, { 3877, 0.3f, 0.2f }, { 5203, 0.2f, 0.12f }, { 7010, 0.1f, 0.07f }),
              pitch * vary(t, 0.03f), amp, ring * vary(t, 0.1f), 0);
}
static void thud(track *t, float at, float pitch, float amp, float decay) { add_tone(t, at, 0.002f, decay, 150 * pitch, 66 * pitch, 0.035f, amp * 0.75f, 0); }

static void footstep(track *t, int s, int variant) {
    (void)variant;
    const float toe = R(0.07f, 0.1f), a = vary(t, 0.12f), p = vary(t, 0.08f);
    switch (s) {
    case SAND:
        thud(t, 0, 0.8f, 0.25f, 0.08f);
        add_burst(t, 0, 0.02f, 0.16f, BAND, 1900 * p, 1100, 0.6f, 0.7f * a, 0);
        add_burst(t, toe, 0.03f, 0.18f, BAND, 3000 * p, 1700, 0.6f, 0.45f, 0);
        add_grains(t, 0.01f, 0.2f, 500, 2200, 6500, 0.004f, 0.16f);
        break;
    case DIRT:
        thud(t, 0, 0.9f * p, 0.35f, 0.09f);
        add_burst(t, 0, 0.003f, 0.09f, BAND, 700 * p, 380, 0.7f, 0.8f * a, 0);
        add_burst(t, toe, 0.012f, 0.1f, BAND, 1300 * p, 800, 0.7f, 0.35f, 0);
        add_grains(t, 0.005f, 0.16f, 160, 900, 3800, 0.006f, 0.32f);
        break;
    case GRASS:
        thud(t, 0, 0.8f, 0.3f, 0.09f);
        add_burst(t, 0, 0.015f, 0.12f, BAND, 2600 * p, 3600, 0.5f, 0.35f * a, 0);
        add_burst(t, toe, 0.025f, 0.16f, BAND, 4200 * p, 3000, 0.5f, 0.28f, 0);
        add_grains(t, 0, 0.24f, 260, 1800, 7000, 0.006f, 0.4f);
        break;
    case ROCK:
        thud(t, 0, 1.2f, 0.3f, 0.05f);
        stone_knock(t, 0, 0.55f * p, 0.3f);
        add_burst(t, 0, 0.001f, 0.035f, BAND, 1500 * p, 900, 0.7f, 0.8f * a, 0);
        add_burst(t, toe, 0.01f, 0.09f, BAND, 3400 * p, 2300, 0.8f, 0.22f, 0);
        add_grains(t, 0.02f, 0.15f, 90, 1800, 5500, 0.008f, 0.3f);
        break;
    case SNOW: /* crystals breaking: dense grains with a creak */
        thud(t, 0, 0.7f, 0.25f, 0.1f);
        add_burst(t, 0, 0.03f, 0.2f, BAND, 1100 * p, 1700, 0.9f, 0.4f * a, 0);
        add_grains(t, 0, 0.12f, 1400, 900, 3600, 0.006f, 0.34f);
        add_grains(t, toe, 0.18f, 1300, 1300, 4600, 0.005f, 0.26f);
        break;
    case MUD:
        thud(t, 0, 0.7f, 0.3f, 0.1f);
        add_burst(t, 0, 0.012f, 0.13f, BAND, 420 * p, 900, 2.5f, 0.8f * a, 0);
        add_burst(t, toe + 0.05f, 0.03f, 0.1f, BAND, 700 * p, 1900, 4, 0.6f, 0);
        for (int i = 0; i < 5; i++) { const float f = R(350, 800); add_tone(t, R(0.03f, 0.24f), 0.004f, 0.03f, f, f * 2.2f, 0.02f, 0.2f, 0); }
        break;
    case METAL:
        thud(t, 0, 1.1f, 0.4f, 0.07f);
        metal_ring(t, 0, 0.62f * p, 0.16f, 0.42f);
        metal_ring(t, toe, 0.8f * p, 0.06f, 0.3f);
        add_burst(t, 0, 0.001f, 0.03f, BAND, 2200, 1500, 0.8f, 0.35f * a, 0);
        break;
    case WOOD:
        thud(t, 0, 1.1f, 0.4f, 0.08f);
        wood_knock(t, 0, 0.75f * p, 0.38f);
        wood_knock(t, toe, 1.05f * p, 0.14f);
        add_burst(t, 0, 0.002f, 0.04f, BAND, 900, 600, 0.8f, 0.3f * a, 0);
        break;
    case WATER:
        add_burst(t, 0, 0.01f, 0.2f, BAND, 900 * p, 1800, 0.6f, 0.6f * a, 0);
        add_burst(t, 0.04f, 0.04f, 0.3f, BAND, 3600, 2400, 0.5f, 0.28f, 0);
        for (int i = 0; i < 14; i++) { const float f = R(450, 1500); add_tone(t, R(0.03f, 0.35f), 0.003f, R(0.02f, 0.05f), f, f * R(1.2f, 1.9f), 0.025f, R(0.08f, 0.26f), 0); }
        break;
    default: break;
    }
}

static void hit(track *t, int s, int variant) {
    (void)variant;
    const float p = vary(t, 0.07f);
    switch (s) {
    case WOOD:
        thud(t, 0, 1.1f * p, 0.6f, 0.1f);
        wood_knock(t, 0, p, 0.6f);
        add_burst(t, 0, 0.001f, 0.05f, BAND, 1600, 700, 0.6f, 0.8f, 0);
        break;
    case STONE:
        thud(t, 0, 1.3f * p, 0.5f, 0.06f);
        stone_knock(t, 0, p, 0.5f);
        add_burst(t, 0, 0.0008f, 0.05f, BAND, 3200, 1600, 0.6f, 0.9f, 0);
        add_grains(t, 0.03f, 0.25f, 70, 1500, 5000, 0.012f, 0.35f);
        break;
    case METAL:
        thud(t, 0, 1.2f * p, 0.4f, 0.07f);
        metal_ring(t, 0, p, 0.4f, 1);
        add_burst(t, 0, 0.0006f, 0.03f, BAND, 4000, 2500, 0.6f, 0.7f, 0);
        break;
    case FLESH:
        thud(t, 0, 0.9f * p, 0.9f, 0.13f);
        add_burst(t, 0, 0.002f, 0.09f, BAND, 850 * p, 330, 0.8f, 2, 0);
        add_burst(t, 0.012f, 0.006f, 0.08f, BAND, 1500, 700, 2.2f, 1, 0);
        add_grains(t, 0.01f, 0.1f, 90, 500, 1700, 0.012f, 0.3f);
        break;
    default:
        thud(t, 0, 0.8f * p, 0.8f, 0.13f);
        add_burst(t, 0, 0.002f, 0.1f, BAND, 800, 350, 0.6f, 0.9f, 0);
        add_grains(t, 0.02f, 0.25f, 170, 700, 3200, 0.008f, 0.3f);
        break;
    }
}

static void chop(track *t, int p, int variant) {
    (void)p; (void)variant;
    const float k = vary(t, 0.06f);
    thud(t, 0, 1.2f * k, 0.8f, 0.09f);
    wood_knock(t, 0, 1.25f * k, 0.55f);
    add_burst(t, 0, 0.0006f, 0.03f, HIGH, 2500, 1800, 0.7f, 0.6f, 0); /* blade */
    add_burst(t, 0.002f, 0.001f, 0.08f, BAND, 1400 * k, 600, 0.7f, 0.9f, 0);
    add_grains(t, 0.015f, 0.2f, 130, 1100, 4200, 0.012f, 0.4f);      /* splinters */
}
static void mine(track *t, int p, int variant) {
    (void)p; (void)variant;
    const float k = vary(t, 0.06f);
    thud(t, 0, 1.3f * k, 0.6f, 0.07f);
    stone_knock(t, 0, 0.9f * k, 0.6f);
    metal_ring(t, 0, 2.1f * k, 0.13f, 0.6f);                         /* the pick itself */
    add_burst(t, 0, 0.0006f, 0.06f, BAND, 3600, 1300, 0.6f, 0.9f, 0);
    add_grains(t, 0.03f, 0.35f, 90, 1300, 5200, 0.014f, 0.5f);
}
static void tree_fall(track *t, int p, int variant) {
    (void)p; (void)variant;
    for (float at = 0; at < 1.25f; at += R(0.03f, 0.16f)) { /* the trunk gives way ever faster */
        wood_knock(t, at, R(0.7f, 2.2f), R(0.1f, 0.4f) * (0.4f + at));
        add_burst(t, at, 0.001f, R(0.02f, 0.08f), BAND, R(900, 2600), 700, 0.8f, 0.4f, R(-0.4f, 0.4f));
    }
    static const voice_def creak = { { { 0, 90, 0 }, { 0.3f, 140, 0.4f }, { 0.8f, 105, 0.5f }, { 1.3f, 210, 0 } }, 4, { 420, 900, 1600, 2700 }, { 500, 1200, 2100, 3300 }, 90, 0.05f, 0.8f, 37, 0.25f, 0, 2 };
    add_voice(t, 0, &creak, 1, 1, 0.5f);
    add_burst(t, 0.7f, 0.75f, 0.5f, BAND, 700, 2600, 0.5f, 0.5f, 0);  /* leaves rushing down */
    thud(t, 1.5f, 0.6f, 1.6f, 0.6f);
    add_burst(t, 1.5f, 0.003f, 0.6f, LOW, 900, 160, 0.6f, 1.6f, 0);
    add_burst(t, 1.52f, 0.02f, 0.9f, BAND, 3400, 1500, 0.4f, 0.55f, 0);
    add_grains(t, 1.5f, 1.1f, 130, 700, 5000, 0.012f, 0.6f);
    for (int i = 0; i < 6; i++) wood_knock(t, 1.5f + R(0, 0.4f), R(0.6f, 1.5f), 0.35f);
    echo_space(t, 0.9f, 0.6f, 0.2f, 1);
}
static void rubble(track *t, float at, float length, int stones, float amp) {
    for (int i = 0; i < stones; i++) {
        const float u = rng_f(&t->r), when = at + u * u * length, k = R(0.3f, 1.3f);
        stone_knock(t, when, k, amp * R(0.1f, 0.5f) * (1.2f - u));
        thud(t, when, 0.6f + k, amp * 0.3f * (1 - u), 0.07f);
        add_burst(t, when, 0.001f, 0.05f, BAND, 2600 * k, 900 * k, 0.6f, amp * 0.5f * (1 - 0.7f * u), R(-0.5f, 0.5f));
    }
}
static void rock_break(track *t, int p, int variant) {
    (void)p; (void)variant;
    add_burst(t, 0, 0.001f, 0.25f, BAND, 1700, 420, 0.5f, 1.4f, 0);
    thud(t, 0, 0.9f, 1.2f, 0.22f);
    stone_knock(t, 0, 0.5f, 0.8f);
    rubble(t, 0.04f, 0.8f, 22, 0.8f);
    add_grains(t, 0.05f, 0.9f, 130, 900, 5200, 0.01f, 0.4f);
}

/* --- body and movement --- */

static void whoosh(track *t, int p, int variant) {
    (void)variant;
    const float k = vary(t, 0.12f);
    if (p == 0) { /* swing */
        add_burst(t, 0, 0.1f, 0.15f, BAND, 500 * k, 1700 * k, 1.6f, 1, 0);
        add_burst(t, 0.02f, 0.09f, 0.12f, BAND, 1600 * k, 3600 * k, 1.2f, 0.3f, 0);
    } else { /* jump: cloth and breath */
        add_burst(t, 0, 0.05f, 0.14f, BAND, 700 * k, 1500 * k, 0.8f, 0.7f, 0);
        thud(t, 0, 0.8f, 0.4f, 0.08f);
        add_burst(t, 0.02f, 0.06f, 0.12f, BAND, 1300 * k, 950, 3, 0.35f, 0);
    }
}
static void land(track *t, int p, int variant) {
    (void)p; (void)variant;
    thud(t, 0, 0.8f, 1, 0.16f);
    add_burst(t, 0, 0.002f, 0.12f, BAND, 700, 280, 0.6f, 0.9f, 0);
    add_burst(t, 0.03f, 0.02f, 0.14f, BAND, 1800, 1100, 0.7f, 0.3f, 0);
    add_grains(t, 0.01f, 0.2f, 180, 900, 3500, 0.007f, 0.3f);
}
static void splash(track *t, int p, int variant) {
    (void)variant;
    const float size = p ? 0.5f : 1; /* 1 = swimming stroke */
    if (!p) { thud(t, 0, 0.7f, 0.9f, 0.2f); add_burst(t, 0, 0.004f, 0.35f, BAND, 700, 1900, 0.5f, 1.2f, 0); }
    add_burst(t, 0.03f, 0.1f, 0.6f * size + 0.2f, BAND, 1500, 900, 0.5f, 0.6f, 0);
    add_burst(t, 0.06f, 0.09f, 0.7f * size, BAND, 4200, 2800, 0.5f, 0.35f * size, 0);
    for (int i = 0; i < (p ? 26 : 50); i++) {
        const float f = R(320, 1700), u = rng_f(&t->r);
        add_tone(t, 0.05f + u * 0.75f, 0.003f, R(0.02f, 0.07f), f, f * R(1.2f, 2), 0.03f, R(0.04f, 0.22f) * (1.1f - u), R(-0.5f, 0.5f));
    }
}

/* --- small mechanics --- */

static void latch(track *t, float at, float pitch, float amp) {
    add_burst(t, at, 0.0004f, 0.012f, HIGH, 2600 * pitch, 2200 * pitch, 0.8f, amp, 0);
    add_modes(t, at, MODES({ 1250, 0.5f, 0.03f }, { 2130, 0.7f, 0.04f }, { 3470, 0.6f, 0.035f }, { 5230, 0.4f, 0.025f }), pitch * vary(t, 0.05f), amp * 0.6f, 1, 0);
}
enum { PICKUP, DROP, PLACE, REMOVE, DOOR_OPEN, DOOR_CLOSE, SWITCH, LINK, EQUIP, ITEM_BREAK, DRY_FIRE, RELOAD, BOW_DRAW, BOW_RELEASE, ARROW_HIT };
static void mechanic(track *t, int what, int variant) {
    (void)variant;
    const float k = vary(t, 0.05f);
    switch (what) {
    case PICKUP:
        add_burst(t, 0, 0.012f, 0.07f, BAND, 1400 * k, 2600, 0.8f, 0.6f, 0);
        wood_knock(t, 0.05f, 1.9f * k, 0.25f);
        add_burst(t, 0.05f, 0.002f, 0.05f, BAND, 2200, 1500, 0.8f, 0.4f, 0);
        break;
    case DROP:
        thud(t, 0, 1, 0.6f, 0.09f);
        wood_knock(t, 0, 1.2f * k, 0.25f);
        wood_knock(t, 0.09f, 1.5f * k, 0.1f);
        add_burst(t, 0, 0.002f, 0.07f, BAND, 1100, 600, 0.7f, 0.6f, 0);
        break;
    case PLACE:
        thud(t, 0, 0.9f, 1, 0.14f);
        wood_knock(t, 0, 0.7f * k, 0.6f);
        add_burst(t, 0, 0.001f, 0.07f, BAND, 1200, 500, 0.7f, 0.7f, 0);
        for (int i = 0; i < 2; i++) { wood_knock(t, 0.16f + 0.13f * (float)i, 1.5f * k, 0.3f); latch(t, 0.16f + 0.13f * (float)i, 0.8f, 0.3f); }
        break;
    case REMOVE:
        for (int i = 0; i < 4; i++) { const float at = 0.07f * (float)i + R(0, 0.03f); wood_knock(t, at, R(0.9f, 1.8f), 0.35f); add_burst(t, at, 0.001f, 0.06f, BAND, R(1200, 2800), 800, 0.8f, 0.5f, 0); }
        add_burst(t, 0.05f, 0.08f, 0.25f, BAND, 900, 1900, 2.5f, 0.4f, 0);
        thud(t, 0.32f, 0.9f, 0.7f, 0.12f);
        wood_knock(t, 0.32f, 0.8f, 0.4f);
        break;
    case DOOR_OPEN: case DOOR_CLOSE: {
        const int shut = what == DOOR_CLOSE;
        const float creak_at = shut ? 0 : 0.1f, slam = shut ? 0.42f : 0.62f;
        static const voice_def creak = { { { 0, 160, 0 }, { 0.12f, 230, 0.35f }, { 0.3f, 190, 0.45f }, { 0.5f, 290, 0 } }, 4, { 650, 1350, 2300, 3600 }, { 760, 1600, 2700, 3900 }, 80, 0.03f, 0.75f, 48, 0.2f, 0, 1.6f };
        if (!shut) { latch(t, 0, 0.7f, 0.5f); latch(t, 0.06f, 0.9f, 0.35f); }
        add_voice(t, creak_at, &creak, k * (shut ? 1.15f : 1), shut ? 0.75f : 1, 0.7f);
        add_burst(t, creak_at, 0.15f, 0.3f, BAND, 500, 900, 0.8f, 0.15f, 0);
        thud(t, slam, 0.9f, shut ? 1 : 0.35f, 0.16f);
        wood_knock(t, slam, 0.6f, shut ? 0.7f : 0.2f);
        if (shut) { latch(t, slam + 0.03f, 0.7f, 0.5f); add_burst(t, slam, 0.002f, 0.1f, BAND, 800, 300, 0.6f, 0.7f, 0); }
        break;
    }
    case SWITCH: latch(t, 0, 0.8f, 0.8f); latch(t, 0.045f, 1.15f, 0.5f); thud(t, 0, 2, 0.3f, 0.03f); break;
    case LINK: latch(t, 0, 1.1f, 0.6f); add_burst(t, 0.03f, 0.002f, 0.07f, BAND, 5200, 6500, 3, 0.35f, 0); add_fm(t, 0.05f, 0.004f, 0.25f, 620, 1.5f, 1.5f, 0.1f, 0.25f, 0); break;
    case EQUIP:
        add_burst(t, 0, 0.04f, 0.12f, BAND, 1100 * k, 2300, 0.7f, 0.7f, 0);
        add_burst(t, 0.13f, 0.03f, 0.1f, BAND, 1800 * k, 1200, 0.8f, 0.4f, 0);
        latch(t, 0.2f, 0.75f, 0.35f);
        break;
    case ITEM_BREAK:
        add_burst(t, 0, 0.0005f, 0.07f, BAND, 3000, 1200, 0.6f, 1, 0);
        wood_knock(t, 0, 1.6f, 0.5f);
        metal_ring(t, 0.01f, 1.5f, 0.2f, 0.5f);
        for (int i = 0; i < 5; i++) latch(t, 0.1f + R(0, 0.3f), R(0.6f, 1.4f), R(0.1f, 0.35f));
        break;
    case DRY_FIRE: latch(t, 0, 1.1f, 0.9f); latch(t, 0.018f, 0.8f, 0.4f); break;
    case RELOAD: /* magazine out, in, bolt */
        latch(t, 0, 0.8f, 0.5f);
        add_burst(t, 0.03f, 0.05f, 0.1f, BAND, 1700, 2600, 1.2f, 0.25f, 0);
        add_burst(t, 0.42f, 0.04f, 0.06f, BAND, 2300, 1500, 1.2f, 0.25f, 0);
        thud(t, 0.52f, 1.5f, 0.5f, 0.05f); latch(t, 0.52f, 0.65f, 0.8f);
        add_burst(t, 0.8f, 0.03f, 0.06f, BAND, 2600, 3800, 1.5f, 0.35f, 0); latch(t, 0.86f, 0.9f, 0.6f);
        latch(t, 0.97f, 0.75f, 0.9f); thud(t, 0.97f, 1.7f, 0.4f, 0.04f);
        break;
    case BOW_DRAW:
        for (int i = 0; i < 26; i++) { const float u = (float)i / 26; add_click(t, 0.05f + 0.6f * u + R(0, 0.02f), R(500, 900) * (1 + u), 0.02f, 0.25f * (0.4f + u), 0); }
        add_burst(t, 0, 0.35f, 0.35f, BAND, 500, 1100, 3, 0.35f, 0);
        break;
    case BOW_RELEASE:
        add_modes(t, 0, MODES({ 98, 1, 0.22f }, { 196, 0.6f, 0.16f }, { 297, 0.4f, 0.12f }, { 610, 0.25f, 0.06f }), k, 0.7f, 1, 0);
        add_burst(t, 0, 0.001f, 0.03f, BAND, 2400, 1500, 0.7f, 0.6f, 0);
        add_burst(t, 0.01f, 0.03f, 0.16f, BAND, 2800, 1200, 1.3f, 0.5f, 0);
        break;
    case ARROW_HIT:
        thud(t, 0, 1.5f, 0.6f, 0.06f);
        wood_knock(t, 0, 1.4f * k, 0.5f);
        add_burst(t, 0, 0.0005f, 0.04f, BAND, 2600, 1100, 0.7f, 0.8f, 0);
        for (int i = 0; i < 7; i++) add_tone(t, 0.01f + 0.022f * (float)i, 0.002f, 0.03f, 190 * k, 180, 0.02f, 0.4f * powf(0.7f, (float)i), 0); /* shaft trembling */
        break;
    default: break;
    }
}

static void collapse(track *t, int p, int variant) {
    (void)p; (void)variant;
    for (int i = 0; i < 26; i++) {
        const float u = rng_f(&t->r), at = u * u * 1.5f, a = 1 - 0.6f * u;
        if (i % 3) wood_knock(t, at, R(0.4f, 1.4f), 0.5f * a); else metal_ring(t, at, R(0.4f, 0.9f), 0.13f * a, 0.5f);
        thud(t, at, R(0.5f, 1), 0.8f * a, 0.2f);
        add_burst(t, at, 0.002f, R(0.05f, 0.2f), BAND, R(700, 2600), 400, 0.6f, 0.7f * a, R(-0.6f, 0.6f));
    }
    add_burst(t, 0, 0.1f, 1.8f, LOW, 700, 120, 0.6f, 1, 0);
    rubble(t, 0.3f, 1.6f, 16, 0.4f);
    add_burst(t, 0.3f, 0.4f, 1.6f, BAND, 2600, 1200, 0.4f, 0.25f, 0);
    echo_space(t, 1, 0.6f, 0.2f, 1);
}

/* --- interface --- */

static void bell(track *t, float at, float f, float amp, float decay) {
    add_fm(t, at, 0.003f, decay, f, 2.0f, 0.9f, decay * 0.35f, amp, 0);
    add_tone(t, at, 0.004f, decay * 0.7f, f * 2.003f, f * 2.003f, 0.01f, amp * 0.16f, 0);
}
enum { UI_OPEN, UI_CLOSE, UI_CLICK, UI_HOVER, UI_ERROR, UI_MESSAGE, UI_RESEARCH, UI_SKILL, UI_CRAFTED, UI_CRAFT_FAIL, UI_HEAL };
static void interface(track *t, int what, int variant) {
    (void)variant;
    switch (what) {
    case UI_OPEN: add_burst(t, 0, 0.05f, 0.1f, BAND, 700, 1900, 1, 0.35f, 0); bell(t, 0.02f, 440, 0.2f, 0.2f); bell(t, 0.07f, 659.3f, 0.16f, 0.25f); break;
    case UI_CLOSE: add_burst(t, 0, 0.03f, 0.1f, BAND, 1700, 600, 1, 0.35f, 0); bell(t, 0, 587.3f, 0.16f, 0.2f); bell(t, 0.05f, 392, 0.18f, 0.22f); break;
    case UI_CLICK: add_tone(t, 0, 0.001f, 0.045f, 1500, 900, 0.01f, 0.5f, 0); add_burst(t, 0, 0.0005f, 0.012f, BAND, 3000, 2400, 0.8f, 0.4f, 0); break;
    case UI_HOVER: add_tone(t, 0, 0.003f, 0.035f, 1250, 1150, 0.01f, 0.4f, 0); break;
    case UI_ERROR: for (int i = 0; i < 2; i++) { add_fm(t, 0.12f * (float)i, 0.004f, 0.14f, 196, 1, 2.2f, 0.2f, 0.5f, 0); add_tone(t, 0.12f * (float)i, 0.004f, 0.14f, 207.6f, 207.6f, 0.01f, 0.25f, 0); } break;
    case UI_MESSAGE: bell(t, 0, 587.3f, 0.3f, 0.4f); bell(t, 0.11f, 880, 0.24f, 0.6f); break;
    case UI_RESEARCH: { static const float f[] = { 293.7f, 440, 587.3f, 740, 880, 1174.7f }; for (int i = 0; i < 6; i++) bell(t, 0.09f * (float)i, f[i], 0.22f, 1.5f); add_tone(t, 0, 0.3f, 1.6f, 146.8f, 146.8f, 0.01f, 0.2f, 0); echo_space(t, 1.6f, 0.4f, 0.3f, 1); break; }
    case UI_SKILL: { static const float f[] = { 392, 493.9f, 587.3f, 784 }; for (int i = 0; i < 4; i++) bell(t, 0.075f * (float)i, f[i], 0.25f, 0.9f); echo_space(t, 1.1f, 0.4f, 0.25f, 1); break; }
    case UI_CRAFTED: wood_knock(t, 0, 1.3f, 0.35f); latch(t, 0.01f, 0.8f, 0.25f); bell(t, 0.07f, 523.3f, 0.22f, 0.4f); bell(t, 0.15f, 784, 0.2f, 0.7f); break;
    case UI_CRAFT_FAIL: wood_knock(t, 0, 0.8f, 0.5f); add_fm(t, 0.03f, 0.006f, 0.22f, 233, 1, 1.5f, 0.2f, 0.4f, 0); add_fm(t, 0.16f, 0.006f, 0.35f, 174.6f, 1, 1.5f, 0.2f, 0.45f, 0); break;
    case UI_HEAL: add_burst(t, 0, 0.06f, 0.2f, BAND, 2400, 3400, 0.7f, 0.25f, 0); add_burst(t, 0.2f, 0.05f, 0.15f, BAND, 2900, 2000, 0.7f, 0.2f, 0); bell(t, 0.1f, 523.3f, 0.12f, 0.9f); bell(t, 0.22f, 659.3f, 0.12f, 0.9f); break;
    default: break;
    }
}

static void eat(track *t, int p, int variant) {
    (void)p; (void)variant;
    for (int i = 0; i < 3; i++) {
        const float at = 0.24f * (float)i + R(0, 0.04f);
        add_grains(t, at, 0.11f, 420, 700, 3300, 0.007f, 0.6f - 0.12f * (float)i);
        add_burst(t, at, 0.01f, 0.1f, BAND, 900, 500, 1.2f, 0.4f, 0);
        add_burst(t, at + 0.12f, 0.02f, 0.05f, BAND, 500, 900, 3, 0.2f, 0);
    }
}
static void drink(track *t, int p, int variant) {
    (void)p; (void)variant;
    for (int i = 0; i < 3; i++) {
        const float at = 0.03f + 0.3f * (float)i, k = vary(t, 0.1f);
        add_tone(t, at, 0.01f, 0.09f, 240 * k, 520 * k, 0.05f, 0.8f, 0);
        add_tone(t, at + 0.08f, 0.006f, 0.07f, 420 * k, 230 * k, 0.04f, 0.5f, 0);
        add_burst(t, at, 0.02f, 0.12f, BAND, 700, 1400, 2, 0.3f, 0);
        for (int j = 0; j < 4; j++) { const float f = R(500, 1100); add_tone(t, at + R(0, 0.16f), 0.002f, 0.03f, f, f * 1.5f, 0.02f, 0.14f, 0); }
    }
}

/* --- weapons --- */

typedef struct gun { float crack, body, thump, thump_f, tail, tail_amp, bright; } gun;
static void shot(track *t, int p, int variant) {
    (void)variant;
    static const gun guns[] = { { 0.8f, 0.9f, 0.8f, 1.25f, 0.5f, 0.2f, 1.1f }, { 1, 1, 1, 1, 0.9f, 0.3f, 1 }, { 0.7f, 1.6f, 1.6f, 0.75f, 0.9f, 0.35f, 0.7f }, { 1.2f, 1.3f, 1.4f, 0.8f, 1.6f, 0.45f, 0.95f } };
    const gun *g = &guns[p];
    const float k = vary(t, 0.04f);
    add_burst(t, 0, 0.0003f, 0.035f, HIGH, 1500 * g->bright, 1100, 0.7f, 2.2f * g->crack, 0);
    add_burst(t, 0, 0.0008f, 0.18f, LOW, 5200 * g->bright * k, 500, 0.7f, 2.4f * g->body, 0);
    add_burst(t, 0.004f, 0.002f, 0.26f, BAND, 1100 * k, 320, 0.6f, 1.8f * g->body, 0);
    add_tone(t, 0, 0.001f, 0.13f, 210 * g->thump_f * k, 62 * g->thump_f, 0.03f, 0.9f * g->thump, 0);
    drive_track(t, 2.6f);
    /* The report rolls off the land: a few slaps, then a dull tail */
    for (int i = 0; i < 5; i++) add_burst(t, 0.07f + 0.075f * (float)i * vary(t, 0.3f), 0.012f, g->tail * 0.35f, LOW, 1500 - 180 * (float)i, 300, 0.6f, g->tail_amp * powf(0.72f, (float)i), 0);
    add_burst(t, 0.03f, 0.03f, g->tail, LOW, 1100, 180, 0.6f, g->tail_amp * 1.2f, 0);
    if (p != 2) { latch(t, 0.05f, 0.9f, 0.08f); latch(t, 0.085f, 1.1f, 0.06f); }
    echo_space(t, 0.6f + g->tail * 0.7f, 0.65f, 0.16f, 1);
}
static void laser(track *t, int p, int variant) {
    (void)p; (void)variant;
    const float k = vary(t, 0.03f);
    add_tone(t, 0, 0.001f, 0.22f, 3600 * k, 420, 0.05f, 0.7f, 0);
    add_fm(t, 0, 0.001f, 0.2f, 880 * k, 2.51f, 5, 0.12f, 0.5f, 0);
    add_burst(t, 0, 0.0005f, 0.04f, HIGH, 5000, 3500, 0.8f, 0.35f, 0);
    add_tone(t, 0, 0.002f, 0.12f, 160, 70, 0.03f, 0.6f, 0);
    echo_space(t, 0.5f, 0.4f, 0.12f, 1);
}
static void plasma(track *t, int p, int variant) {
    (void)p; (void)variant;
    const float k = vary(t, 0.04f);
    add_fm(t, 0, 0.004f, 0.4f, 150 * k, 1.41f, 9, 0.35f, 0.9f, 0);
    add_tone(t, 0, 0.003f, 0.35f, 620 * k, 90, 0.12f, 0.7f, 0);
    add_burst(t, 0, 0.004f, 0.35f, BAND, 2600, 400, 1.6f, 1, 0);
    add_tone(t, 0, 0.002f, 0.22f, 120, 45, 0.05f, 0.9f, 0);
    drive_track(t, 1.6f);
    echo_space(t, 0.8f, 0.5f, 0.15f, 1);
}
static void coilgun(track *t, int p, int variant) {
    (void)p; (void)variant;
    for (int i = 0; i < 5; i++) add_tone(t, 0.011f * (float)i, 0.001f, 0.05f, 900 + 420 * (float)i, 2200 + 500 * (float)i, 0.02f, 0.35f, 0); /* coils firing in turn */
    add_burst(t, 0.05f, 0.0003f, 0.05f, HIGH, 2200, 1200, 0.7f, 1.4f, 0);
    add_tone(t, 0.05f, 0.001f, 0.28f, 260, 42, 0.05f, 1.6f, 0);
    add_burst(t, 0.05f, 0.001f, 0.2f, LOW, 5000, 300, 0.7f, 1.4f, 0);
    drive_track(t, 2);
    metal_ring(t, 0.06f, 2.3f, 0.07f, 0.8f);
    add_tone(t, 0.1f, 0.05f, 0.8f, 1900, 240, 0.3f, 0.07f, 0);   /* capacitors winding down */
    echo_space(t, 1.3f, 0.5f, 0.2f, 1);
}
static void tesla(track *t, int p, int variant) {
    (void)p; (void)variant;
    for (float at = 0; at < 0.42f; at += R(0.004f, 0.016f)) {
        const float a = 1 - at * 1.8f;
        add_burst(t, at, 0.0002f, R(0.004f, 0.02f), HIGH, R(1800, 5000), 2000, 0.9f, R(0.3f, 1) * a, 0);
        add_click(t, at, R(900, 4200), 0.012f, 0.4f * a, 0);
    }
    for (int k = 1; k < 9; k++) add_tone(t, 0, 0.002f, 0.45f, 100 * (float)k, 100 * (float)k, 0.01f, 0.35f / (float)k, 0);
    drive_track(t, 2);
    echo_space(t, 0.6f, 0.3f, 0.12f, 1);
}
static void explosion(track *t, int p, int variant) {
    (void)p; (void)variant;
    add_burst(t, 0, 0.0006f, 0.12f, LOW, 7000, 900, 0.7f, 2, 0);
    add_burst(t, 0, 0.004f, 1.4f, LOW, 1700, 140, 0.7f, 2.6f, 0);
    add_burst(t, 0.01f, 0.01f, 0.9f, BAND, 900, 260, 0.5f, 1.6f, 0);
    add_tone(t, 0, 0.002f, 0.55f, 120, 36, 0.09f, 1.3f, 0);
    drive_track(t, 2.8f);
    add_burst(t, 0.1f, 0.15f, 2.2f, LOW, 600, 100, 0.6f, 0.5f, 0);
    add_grains(t, 0.25f, 1.8f, 70, 800, 4500, 0.012f, 0.16f);
    rubble(t, 0.35f, 1.6f, 14, 0.12f);
    echo_space(t, 1.8f, 0.65f, 0.22f, 1);
}
static void ricochet(track *t, int p, int variant) {
    (void)p; (void)variant;
    const float k = vary(t, 0.18f);
    metal_ring(t, 0, 1.8f * k, 0.3f, 0.25f);
    add_burst(t, 0, 0.0004f, 0.02f, HIGH, 3000, 2500, 0.8f, 0.8f, 0);
    add_fm(t, 0.004f, 0.01f, 0.4f, 2300 * k, 1.007f, 0.8f, 0.3f, 0.05f, 0);
    add_tone(t, 0.004f, 0.02f, 0.45f, 3100 * k, 1250 * k, 0.25f, 0.4f, 0);
    add_burst(t, 0.004f, 0.02f, 0.35f, BAND, 3200 * k, 1300 * k, 9, 0.7f, 0);
}
static void turret(track *t, int p, int variant) {
    (void)p; (void)variant;
    add_burst(t, 0, 0.0004f, 0.03f, HIGH, 2000, 1200, 0.7f, 1, 0);
    add_burst(t, 0, 0.001f, 0.1f, LOW, 3000, 400, 0.7f, 1.5f, 0);
    add_tone(t, 0, 0.001f, 0.09f, 240, 80, 0.025f, 0.7f, 0);
    add_burst(t, 0, 0.001f, 0.12f, BAND, 1300, 500, 0.6f, 1.2f, 0);
    drive_track(t, 2.4f);
    metal_ring(t, 0.02f, 1.3f, 0.12f, 0.35f);
    latch(t, 0.05f, 0.8f, 0.25f);
    echo_space(t, 0.7f, 0.6f, 0.14f, 1);
}

/* --- creatures --- */

enum { HOWL, W_GROWL, W_ATTACK, W_DIE, GRUNT, B_ATTACK, B_DIE, D_CALL, D_DIE, ROAR, BE_ATTACK, BE_DIE, MOAN, M_ATTACK, M_DIE, SHOUT, H_ATTACK, H_DIE, HURT, DEATH, COUGH };
static void throat(track *t, int what, int variant) {
    /* keys (time, pitch, level), formants at the start and end, width, breath, rough, rough Hz, jitter, vibrato, drive */
    static const voice_def v[] = {
        [HOWL] = { { { 0, 290, 0 }, { 0.35f, 400, 0.6f }, { 0.9f, 565, 1 }, { 1.9f, 590, 1 }, { 2.6f, 520, 0.7f }, { 3.2f, 350, 0 } }, 6, { 480, 950, 2300, 3300 }, { 420, 800, 2200, 3300 }, 110, 0.06f, 0.05f, 24, 0.015f, 0.012f, 0.9f },
        [W_GROWL] = { { { 0, 78, 0 }, { 0.2f, 92, 0.8f }, { 0.9f, 84, 1 }, { 1.4f, 74, 0 } }, 4, { 420, 1150, 2300, 3500 }, { 520, 1250, 2500, 3500 }, 160, 0.35f, 0.75f, 27, 0.12f, 0, 2.4f },
        [W_ATTACK] = { { { 0, 190, 0 }, { 0.04f, 330, 1 }, { 0.15f, 280, 1 }, { 0.36f, 130, 0 } }, 4, { 700, 1400, 2700, 3900 }, { 480, 1100, 2400, 3600 }, 170, 0.35f, 0.6f, 60, 0.15f, 0, 3 },
        [W_DIE] = { { { 0, 520, 0 }, { 0.06f, 880, 1 }, { 0.3f, 700, 0.8f }, { 0.55f, 760, 0.6f }, { 1, 330, 0 } }, 5, { 750, 1500, 2700, 3700 }, { 480, 1100, 2400, 3400 }, 130, 0.12f, 0.25f, 31, 0.05f, 0.02f, 1.4f },
        [GRUNT] = { { { 0, 62, 0 }, { 0.05f, 84, 1 }, { 0.16f, 78, 0.9f }, { 0.3f, 58, 0 } }, 4, { 330, 880, 1750, 2900 }, { 280, 780, 1600, 2800 }, 150, 0.4f, 0.6f, 42, 0.15f, 0, 2.4f },
        [B_ATTACK] = { { { 0, 240, 0 }, { 0.08f, 560, 0.9f }, { 0.35f, 690, 1 }, { 0.8f, 330, 0 } }, 4, { 900, 1700, 3000, 4200 }, { 750, 1500, 2700, 4000 }, 220, 0.25f, 0.65f, 74, 0.1f, 0, 2.6f },
        [B_DIE] = { { { 0, 380, 0 }, { 0.1f, 820, 1 }, { 0.6f, 640, 0.9f }, { 0.9f, 300, 0.5f }, { 1.3f, 95, 0 } }, 5, { 900, 1700, 3000, 4200 }, { 400, 1000, 2100, 3400 }, 200, 0.25f, 0.6f, 58, 0.09f, 0.02f, 2.4f },
        [D_CALL] = { { { 0, 240, 0 }, { 0.12f, 420, 0.9f }, { 0.45f, 455, 1 }, { 0.9f, 260, 0 } }, 4, { 580, 1300, 2500, 3600 }, { 460, 1050, 2300, 3500 }, 140, 0.12f, 0.35f, 36, 0.04f, 0.02f, 1.4f },
        [D_DIE] = { { { 0, 430, 0 }, { 0.08f, 690, 1 }, { 0.4f, 560, 0.8f }, { 0.95f, 250, 0 } }, 4, { 700, 1500, 2700, 3800 }, { 450, 1000, 2300, 3500 }, 150, 0.2f, 0.4f, 41, 0.06f, 0.03f, 1.6f },
        [ROAR] = { { { 0, 58, 0 }, { 0.25f, 98, 0.9f }, { 0.8f, 124, 1 }, { 1.5f, 86, 0.8f }, { 2.1f, 52, 0 } }, 5, { 340, 900, 1900, 3000 }, { 420, 850, 1800, 2900 }, 170, 0.45f, 0.7f, 24, 0.14f, 0, 3.2f },
        [BE_ATTACK] = { { { 0, 80, 0 }, { 0.07f, 150, 1 }, { 0.3f, 125, 1 }, { 0.65f, 66, 0 } }, 4, { 560, 1150, 2200, 3300 }, { 380, 850, 1900, 3000 }, 190, 0.45f, 0.7f, 33, 0.16f, 0, 3.4f },
        [BE_DIE] = { { { 0, 120, 0 }, { 0.15f, 165, 1 }, { 0.8f, 110, 0.8f }, { 1.3f, 74, 0.5f }, { 1.9f, 42, 0 } }, 5, { 520, 1050, 2100, 3200 }, { 300, 700, 1700, 2800 }, 160, 0.45f, 0.6f, 21, 0.12f, 0.01f, 2.6f },
        [MOAN] = { { { 0, 82, 0 }, { 0.4f, 112, 0.8f }, { 1, 98, 1 }, { 1.5f, 118, 0.7f }, { 2, 74, 0 } }, 5, { 620, 1050, 2350, 3300 }, { 330, 780, 2150, 3200 }, 100, 0.3f, 0.5f, 19, 0.08f, 0.015f, 1.9f },
        [M_ATTACK] = { { { 0, 120, 0 }, { 0.06f, 235, 1 }, { 0.3f, 205, 1 }, { 0.6f, 95, 0 } }, 4, { 760, 1250, 2600, 3500 }, { 560, 1050, 2300, 3300 }, 150, 0.4f, 0.75f, 52, 0.16f, 0, 3.4f },
        [M_DIE] = { { { 0, 170, 0 }, { 0.1f, 215, 1 }, { 0.6f, 140, 0.8f }, { 1.1f, 88, 0.5f }, { 1.6f, 55, 0 } }, 5, { 720, 1200, 2500, 3400 }, { 320, 750, 2200, 3200 }, 120, 0.4f, 0.6f, 23, 0.12f, 0.02f, 2.4f },
        [SHOUT] = { { { 0, 140, 0 }, { 0.05f, 205, 0.9f }, { 0.18f, 255, 1 }, { 0.32f, 215, 0.8f }, { 0.48f, 135, 0 } }, 5, { 520, 1750, 2550, 3500 }, { 390, 2050, 2700, 3500 }, 95, 0.1f, 0.15f, 60, 0.02f, 0, 1.6f },
        [H_ATTACK] = { { { 0, 130, 0 }, { 0.04f, 215, 1 }, { 0.14f, 190, 0.9f }, { 0.32f, 110, 0 } }, 4, { 700, 1180, 2550, 3450 }, { 580, 1000, 2450, 3400 }, 110, 0.22f, 0.35f, 66, 0.05f, 0, 2 },
        [H_DIE] = { { { 0, 170, 0 }, { 0.07f, 235, 1 }, { 0.4f, 165, 0.8f }, { 0.8f, 110, 0.4f }, { 1.2f, 78, 0 } }, 5, { 720, 1200, 2550, 3450 }, { 420, 880, 2400, 3400 }, 110, 0.25f, 0.35f, 34, 0.05f, 0.01f, 1.8f },
        [HURT] = { { { 0, 125, 0 }, { 0.03f, 185, 1 }, { 0.12f, 155, 0.8f }, { 0.28f, 100, 0 } }, 4, { 560, 1050, 2450, 3400 }, { 450, 930, 2400, 3400 }, 110, 0.25f, 0.3f, 55, 0.05f, 0, 1.6f },
        [DEATH] = { { { 0, 160, 0 }, { 0.08f, 205, 1 }, { 0.5f, 140, 0.8f }, { 1.1f, 95, 0.4f }, { 1.8f, 66, 0 } }, 5, { 690, 1150, 2500, 3450 }, { 380, 820, 2300, 3300 }, 110, 0.35f, 0.35f, 27, 0.05f, 0.015f, 1.7f },
        [COUGH] = { { { 0, 120, 0 }, { 0.015f, 165, 1 }, { 0.09f, 135, 0.7f }, { 0.22f, 95, 0 } }, 4, { 680, 1250, 2500, 3500 }, { 520, 1050, 2400, 3400 }, 190, 0.7f, 0.4f, 70, 0.1f, 0, 2.4f },
    };
    const float k = vary(t, 0.05f) * (1 + 0.05f * (float)(variant - 1)), s = vary(t, 0.08f);
    add_voice(t, 0, &v[what], k, s, 1);
    switch (what) {
    case HOWL: echo_space(t, 2.6f, 0.45f, 0.35f, 0.8f); break;
    case GRUNT: add_voice(t, 0.36f, &v[what], k * 0.93f, s * 0.8f, 0.8f); add_burst(t, 0, 0.03f, 0.2f, BAND, 700, 400, 1.5f, 0.15f, 0); break;
    case COUGH: add_burst(t, 0, 0.002f, 0.09f, BAND, 1500, 900, 0.7f, 0.5f, 0); add_voice(t, 0.3f, &v[what], k * 0.94f, s, 0.75f); add_burst(t, 0.3f, 0.002f, 0.08f, BAND, 1400, 900, 0.7f, 0.35f, 0); break;
    case ROAR: case BE_DIE: add_voice(t, 0.02f, &v[what], k * 0.5f, s, 0.5f); echo_space(t, 1.2f, 0.6f, 0.15f, 1); break;
    case MOAN: case M_DIE: add_voice(t, 0.03f, &v[what], k * 0.75f, s, 0.45f); echo_space(t, 0.9f, 0.6f, 0.12f, 1); break;
    case M_ATTACK: case BE_ATTACK: add_voice(t, 0, &v[what], k * 0.52f, s, 0.5f); break;
    case W_DIE: case D_CALL: case SHOUT: echo_space(t, 0.9f, 0.5f, 0.1f, 1); break;
    default: break;
    }
}
static void crawler(track *t, int p, int variant) {
    (void)variant;
    const float length = p == 0 ? 0.8f : p == 1 ? 0.35f : 1.1f;
    if (p == 0) add_burst(t, 0, 0.12f, 0.75f, BAND, 5200, 3800, 0.9f, 0.5f, 0);
    if (p == 1) { add_burst(t, 0, 0.004f, 0.3f, BAND, 3200, 6200, 1.2f, 0.9f, 0); add_fm(t, 0, 0.004f, 0.28f, 740, 1.31f, 6, 0.2f, 0.4f, 0); }
    if (p == 2) { add_burst(t, 0, 0.01f, 1, BAND, 5600, 900, 1.6f, 0.8f, 0); add_fm(t, 0, 0.01f, 0.8f, 1050, 1.37f, 5, 0.6f, 0.3f, 0); add_tone(t, 0, 0.01f, 0.9f, 1500, 180, 0.5f, 0.25f, 0); }
    float gap = p == 2 ? 0.012f : 0.022f; /* mandibles chattering */
    for (float at = 0.01f; at < length; at += gap * vary(t, 0.35f)) {
        add_modes(t, at, MODES({ 1700, 0.8f, 0.012f }, { 2900, 1, 0.01f }, { 4700, 0.6f, 0.007f }), vary(t, 0.15f), 0.55f * (1 - 0.6f * at / length), 1, 0);
        if (p == 2) gap *= 1.045f;
    }
}
enum { DRONE_ALERT, DRONE_SHOOT, DRONE_DIE };
static void drone(track *t, int p, int variant) {
    (void)variant;
    if (p == DRONE_ALERT) for (int i = 0; i < 3; i++) { const float at = 0.13f * (float)i; add_fm(t, at, 0.003f, 0.12f, i == 2 ? 1568 : 1175, 0.5f, 2.2f, 0.3f, 0.5f, 0); add_tone(t, at, 0.002f, 0.1f, 2350, 2350, 0.01f, 0.15f, 0); }
    if (p == DRONE_SHOOT) {
        add_tone(t, 0, 0.001f, 0.14f, 2600, 300, 0.035f, 0.8f, 0);
        add_burst(t, 0, 0.0004f, 0.07f, BAND, 3500, 900, 0.7f, 1, 0);
        add_tone(t, 0, 0.001f, 0.1f, 180, 70, 0.03f, 0.8f, 0);
        drive_track(t, 1.8f);
    }
    if (p == DRONE_DIE) {
        add_fm(t, 0, 0.004f, 1.3f, 520, 1.01f, 3, 1, 0.2f, 0);
        add_tone(t, 0, 0.004f, 1.2f, 1300, 90, 0.7f, 0.5f, 0);
        add_burst(t, 0, 0.001f, 0.25f, LOW, 4000, 400, 0.7f, 1.2f, 0);
        for (int i = 0; i < 26; i++) add_burst(t, R(0, 1.1f), 0.0003f, 0.02f, HIGH, R(2000, 5000), 2500, 0.9f, R(0.15f, 0.6f), 0);
        thud(t, 1.1f, 0.9f, 1, 0.15f); metal_ring(t, 1.1f, 0.8f, 0.35f, 0.6f); latch(t, 1.24f, 0.7f, 0.4f);
    }
    echo_space(t, 0.7f, 0.5f, 0.12f, 1);
}

/* --- body and world signals --- */

enum { HEARTBEAT, BREATH, GEIGER, RAID_HORN, THUNDER };
static void signal_sound(track *t, int what, int variant) {
    switch (what) {
    case HEARTBEAT:
        add_tone(t, 0, 0.012f, 0.2f, 95, 56, 0.05f, 1, 0); add_tone(t, 0, 0.006f, 0.1f, 190, 115, 0.03f, 0.55f, 0);
        add_tone(t, 0.27f, 0.012f, 0.16f, 110, 64, 0.05f, 0.75f, 0); add_tone(t, 0.27f, 0.006f, 0.09f, 215, 130, 0.03f, 0.42f, 0);
        break;
    case BREATH: /* shivering: the air comes in short pushes */
        for (int i = 0; i < 6; i++) add_burst(t, 0.075f * (float)i, 0.03f, 0.09f, BAND, 1500 + 70 * (float)i, 1800, 1.4f, 0.35f + 0.05f * (float)i, 0);
        add_burst(t, 0.75f, 0.12f, 0.8f, BAND, 1150, 750, 1, 0.9f, 0);
        add_burst(t, 0.75f, 0.15f, 0.7f, BAND, 2900, 2300, 1.3f, 0.25f, 0);
        break;
    case GEIGER: {
        const int clicks = 1 + (int)rng_below(&t->r, 4);
        for (int i = 0; i < clicks; i++) { const float at = i ? R(0.01f, 0.22f) : 0; add_burst(t, at, 0.0002f, 0.004f, HIGH, 1500, 1500, 0.7f, 1, 0); add_modes(t, at, MODES({ 1900, 1, 0.008f }, { 3300, 0.7f, 0.005f }), 1, 0.7f, 1, 0); }
        break;
    }
    case RAID_HORN: /* a cracked siren and a blown horn */
        for (int i = 0; i < 2; i++) {
            static const voice_def horn = { { { 0, 98, 0 }, { 0.12f, 110, 0.9f }, { 0.5f, 116.5f, 1 }, { 1.2f, 116.5f, 0.95f }, { 1.45f, 104, 0 } }, 5, { 330, 720, 1300, 2300 }, { 350, 760, 1400, 2400 }, 160, 0.04f, 0.18f, 29, 0.01f, 0.006f, 3 };
            add_voice(t, 1.6f * (float)i, &horn, 1, i ? 1.35f : 1, 0.8f);
            add_voice(t, 1.6f * (float)i + 0.02f, &horn, 1.498f, i ? 1.35f : 1, 0.4f);
        }
        echo_space(t, 2.4f, 0.5f, 0.3f, 0.9f);
        break;
    case THUNDER: {
        const float near = variant == 0 ? 1 : variant == 1 ? 0.5f : 0.1f;
        if (near > 0.3f) for (int i = 0; i < 9; i++) add_burst(t, R(0, 0.28f), 0.001f, R(0.05f, 0.25f), LOW, R(2500, 7000), 500, 0.6f, near * R(0.5f, 1.3f), R(-0.7f, 0.7f));
        for (int i = 0; i < 16; i++) { const float at = 0.05f + R(0, 1) * R(0, 1) * 3.4f; add_burst(t, at, R(0.08f, 0.35f), R(0.8f, 2), LOW, R(200, 900), 90, 0.7f, R(0.6f, 1.6f) * (1 - at / 5), R(-0.8f, 0.8f)); }
        add_burst(t, 0, 0.2f, 4.6f, LOW, 240, 60, 0.7f, 1.6f, 0);
        drive_track(t, 1.6f);
        echo_space(t, 2.6f, 0.7f, 0.35f, 0.9f);
        break;
    }
    default: break;
    }
}

/* --- loops: machines, fires and places --- */

enum { CRAFT, FLAME, DRONE_HUM, ALARM, CAMPFIRE, FORGE, MACHINE, GENERATOR, TURBINE, PUMP, ELECTRIC,
       WIND, STORM, RAIN, RAIN_ROOF, DUST, BLIZZARD, SEA, NIGHT, DAY, MARSH, CAVE };

static void fire(track *t, float size) {
    const float length = (float)t->n / t->sr;
    add_bed(t, LOW, 170, 0.5f, 0.7f, 1.6f * size, 0.5f, 14, 21);
    add_bed(t, BAND, 520, 0.6f, 0.6f, 0.5f * size, 0.6f, 23, 22);
    add_bed(t, HIGH, 3500, 0.3f, 0.7f, 0.035f, 0.5f, 17, 23);
    add_grains(t, 0, length, 13, 900, 5200, 0.012f, 0.9f);
    for (int i = 0; i < (int)(length * 2.2f); i++) { /* pops with a tail of sparks */
        const float at = R(0, length), pan = R(-0.6f, 0.6f);
        add_burst(t, at, 0.0004f, R(0.01f, 0.035f), BAND, R(900, 3000), 900, 0.8f, R(0.4f, 1.3f), pan);
        for (int j = 0; j < 4; j++) add_click(t, at + R(0.005f, 0.09f), R(1500, 5000), 0.006f, R(0.1f, 0.35f), pan);
    }
}
static void drops(track *t, float per_second, float f0, float f1, float amp) {
    const float length = (float)t->n / t->sr;
    for (int i = 0; i < (int)(per_second * length); i++) {
        const float f = f0 * powf(f1 / f0, rng_f(&t->r)), a = rng_f(&t->r);
        add_tone(t, R(0, length), 0.0008f, R(0.008f, 0.03f), f, f * R(1, 1.5f), 0.01f, amp * a * a * a, R(-1, 1));
    }
}
static void cricket(track *t, float at, float f, int chirps, float amp, float pan) {
    for (int c = 0; c < chirps; c++) for (int k = 0; k < 3; k++) add_tone(t, at + 0.42f * (float)c + 0.024f * (float)k, 0.005f, 0.02f, f, f * 0.985f, 0.01f, amp * (0.6f + 0.2f * (float)k), pan);
}
static void bird(track *t, float at, float f, float amp, float pan) {
    const int n = 2 + (int)rng_below(&t->r, 4);
    const float bend = R(0.7f, 1.35f);
    for (int i = 0; i < n; i++) add_tone(t, at + R(0.12f, 0.17f) * (float)i, 0.012f, 0.09f, f * vary(t, 0.08f), f * bend, 0.05f, amp * vary(t, 0.3f), pan);
}

static void place(track *t, int what, int variant) {
    (void)variant;
    const float length = (float)t->n / t->sr;
    switch (what) {
    case CRAFT: /* hammer, file, fiddling: one bar of handiwork */
        for (int i = 0; i < 4; i++) { const float at = 0.1f + 0.42f * (float)i + R(0, 0.04f); wood_knock(t, at, R(1.2f, 1.45f), 0.5f); thud(t, at, 1.3f, 0.4f, 0.06f); latch(t, at, 0.7f, 0.25f); }
        for (int i = 0; i < 3; i++) { add_burst(t, 1.95f + 0.34f * (float)i, 0.1f, 0.13f, BAND, 2300, 3300, 1.6f, 0.45f, 0.1f); add_burst(t, 2.12f + 0.34f * (float)i, 0.07f, 0.1f, BAND, 3000, 2200, 1.6f, 0.3f, -0.1f); }
        for (int i = 0; i < 5; i++) latch(t, 3.1f + 0.16f * (float)i + R(0, 0.06f), R(0.7f, 1.2f), R(0.12f, 0.3f));
        break;
    case FLAME:
        add_bed(t, LOW, 420, 0.4f, 0.6f, 3.2f, 0.35f, 30, 31); add_bed(t, BAND, 1300, 0.4f, 0.5f, 0.9f, 0.4f, 41, 32); add_bed(t, HIGH, 3800, 0.2f, 0.7f, 0.2f, 0.3f, 25, 33);
        break;
    case DRONE_HUM:
        add_hum(t, 164, 9, 1, 0.3f, 0.35f, 0.25f, 41); add_hum(t, 171, 7, 1.1f, 0.3f, 0.25f, 0.25f, 42); add_hum(t, 82, 4, 0.8f, 0, 0.2f, 0.1f, 43);
        add_bed(t, BAND, 2600, 0.1f, 1.2f, 0.3f, 0.15f, 12, 44);
        break;
    case ALARM: /* two tones, twice per loop */
        for (int i = 0; i < 4; i++) for (int k = 1; k < 8; k += 2) add_tone(t, 0.5f * (float)i, 0.012f, 0.9f, (i % 2 ? 622 : 784) * (float)k, (i % 2 ? 622 : 784) * (float)k, 0.01f, 0.5f / (float)k, 0);
        echo_space(t, 0.8f, 0.4f, 0.15f, 1);
        break;
    case CAMPFIRE: fire(t, 0.45f); break;
    case FORGE:
        fire(t, 0.9f);
        for (int i = 0; i < 3; i++) { const float at = length / 3 * (float)i; add_burst(t, at, 0.7f, 0.9f, BAND, 380, 800, 0.7f, 1.1f, 0); add_burst(t, at, 0.5f, 0.7f, BAND, 1500, 2200, 0.8f, 0.25f, 0); }
        break;
    case MACHINE: {
        add_hum(t, 50, 12, 0.9f, 0.4f, 0.3f, 0.12f, 51); add_hum(t, 147, 6, 1, 0.3f, 0.12f, 0.2f, 52);
        add_bed(t, BAND, 1100, 0.1f, 0.8f, 0.25f, 0.1f, 9, 53);
        const int beats = 12;
        for (int i = 0; i < beats; i++) { const float at = length * (float)i / (float)beats; thud(t, at, 1, i % 3 ? 0.35f : 0.7f, 0.1f); metal_ring(t, at + 0.01f, i % 3 ? 0.9f : 0.6f, 0.05f, 0.3f); add_burst(t, at + 0.16f, 0.03f, 0.1f, BAND, 3400, 2600, 0.8f, 0.2f, 0); }
        break;
    }
    case GENERATOR: { /* a tired two-stroke */
        const int strokes = (int)(length * 23);
        for (int i = 0; i < strokes; i++) {
            const float at = length * (float)i / (float)strokes + R(0, 0.003f), a = vary(t, 0.18f) * (i % 2 ? 0.8f : 1);
            add_tone(t, at, 0.002f, 0.07f, 125, 62, 0.02f, 0.9f * a, 0);
            add_burst(t, at, 0.002f, 0.04f, BAND, 620, 300, 0.7f, 0.9f * a, 0);
        }
        add_hum(t, 46, 14, 0.8f, 0, 0.16f, 0.15f, 61); add_bed(t, BAND, 1900, 0.1f, 0.7f, 0.18f, 0.2f, 10, 62);
        drive_track(t, 1.3f);
        break;
    }
    case TURBINE:
        add_hum(t, 38, 6, 1, 0, 0.35f, 0.2f, 71); add_hum(t, 211, 3, 1.2f, 0, 0.05f, 0.4f, 72);
        for (int i = 0; i < 9; i++) add_burst(t, length * (float)i / 9, 0.34f, 0.6f, BAND, 420, 260, 0.7f, 1.3f, 0);
        for (int i = 0; i < 3; i++) add_modes(t, length * (float)i / 3 + 0.2f, MODES({ 540, 1, 0.3f }, { 812, 0.5f, 0.2f }), 1, 0.04f, 1, 0);
        add_bed(t, LOW, 300, 0.3f, 0.7f, 0.5f, 0.3f, 7, 73);
        break;
    case PUMP:
        add_hum(t, 50, 8, 1, 0.5f, 0.22f, 0.1f, 81);
        for (int i = 0; i < 4; i++) {
            const float at = length * (float)i / 4;
            thud(t, at, 0.9f, 0.8f, 0.14f); latch(t, at + 0.02f, 0.55f, 0.2f);
            add_burst(t, at + 0.12f, 0.16f, 0.4f, BAND, 600, 1300, 1.3f, 0.6f, 0);
            for (int j = 0; j < 9; j++) { const float f = R(260, 800); add_tone(t, at + R(0.2f, 0.75f), 0.005f, 0.05f, f, f * 1.6f, 0.03f, 0.14f, 0); }
        }
        break;
    case ELECTRIC: add_hum(t, 100, 14, 0.75f, 0.2f, 0.3f, 0.12f, 91); add_hum(t, 50, 3, 0.8f, 0, 0.2f, 0.05f, 92); add_bed(t, BAND, 5200, 0.1f, 1.5f, 0.06f, 0.6f, 40, 93); break;
    case WIND:
        add_bed(t, LOW, 260, 0.7f, 0.7f, 1.3f, 0.6f, 7, 101); add_bed(t, BAND, 520, 0.8f, 1.6f, 0.55f, 0.8f, 9, 102); add_bed(t, BAND, 1500, 0.6f, 0.7f, 0.12f, 0.7f, 8, 103);
        break;
    case STORM:
        add_bed(t, LOW, 420, 0.7f, 0.8f, 1.9f, 0.6f, 13, 111); add_bed(t, BAND, 760, 0.8f, 3, 0.8f, 0.8f, 17, 112); add_bed(t, BAND, 2100, 0.6f, 0.7f, 0.4f, 0.6f, 15, 113); add_bed(t, LOW, 90, 0.3f, 0.8f, 1.6f, 0.6f, 9, 114);
        break;
    case RAIN:
        add_bed(t, HIGH, 2200, 0.1f, 0.6f, 0.1f, 0.15f, 9, 121); add_bed(t, BAND, 1100, 0.1f, 0.4f, 0.3f, 0.15f, 7, 122); add_bed(t, LOW, 420, 0.2f, 0.6f, 0.4f, 0.2f, 8, 123);
        drops(t, 260, 1200, 6000, 0.45f); drops(t, 40, 450, 1400, 0.4f);
        break;
    case RAIN_ROOF:
        add_bed(t, BAND, 700, 0.1f, 0.5f, 0.35f, 0.15f, 9, 131); add_bed(t, HIGH, 3000, 0.1f, 0.6f, 0.04f, 0.1f, 7, 132);
        for (int i = 0; i < (int)(length * 110); i++) { const float a = rng_f(&t->r); add_modes(t, R(0, length), MODES({ 430, 1, 0.03f }, { 870, 0.7f, 0.025f }, { 1650, 0.5f, 0.015f }), R(0.6f, 1.7f), 0.5f * a * a * a, 1, R(-0.9f, 0.9f)); }
        break;
    case DUST:
        add_bed(t, LOW, 380, 0.6f, 0.8f, 1.5f, 0.55f, 11, 141); add_bed(t, BAND, 3300, 0.4f, 0.6f, 0.55f, 0.7f, 12, 142); add_bed(t, BAND, 640, 0.7f, 3.5f, 0.45f, 0.8f, 10, 143);
        add_grains(t, 0, length, 220, 3500, 9000, 0.003f, 0.25f);
        break;
    case BLIZZARD:
        add_bed(t, LOW, 330, 0.7f, 0.7f, 1.4f, 0.6f, 11, 151); add_bed(t, BAND, 980, 0.7f, 6, 0.6f, 0.9f, 13, 152); add_bed(t, BAND, 1650, 0.5f, 8, 0.25f, 0.9f, 11, 153); add_bed(t, HIGH, 4200, 0.2f, 0.7f, 0.2f, 0.5f, 14, 154);
        break;
    case SEA:
        add_bed(t, LOW, 140, 0.3f, 0.7f, 1.2f, 0.4f, 5, 161); add_bed(t, BAND, 500, 0.3f, 0.5f, 0.15f, 0.3f, 6, 162);
        for (int i = 0; i < 3; i++) { /* swell, break, foam running back */
            const float at = length * ((float)i + R(0, 0.25f)) / 3, pan = R(-0.5f, 0.5f);
            add_burst(t, at, 1.5f, 3, LOW, 350, 900, 0.6f, 1.1f, pan);
            add_burst(t, at + 1.1f, 0.6f, 3.4f, BAND, 1300, 2600, 0.5f, 0.65f, pan * 0.5f);
            add_burst(t, at + 2, 0.8f, 3.6f, HIGH, 3800, 5200, 0.6f, 0.1f, -pan);
        }
        break;
    case NIGHT:
        add_bed(t, LOW, 240, 0.4f, 0.7f, 0.16f, 0.5f, 5, 171); add_bed(t, BAND, 700, 0.4f, 1, 0.03f, 0.6f, 6, 172);
        for (int i = 0; i < 7; i++) cricket(t, R(0, length), i % 2 ? 4150 : 3720, 3 + (int)rng_below(&t->r, 5), R(0.03f, 0.07f), R(-0.9f, 0.9f));
        for (int i = 0; i < 2; i++) { const float at = length * (0.3f + 0.45f * (float)i); add_tone(t, at, 0.06f, 0.35f, 395, 370, 0.1f, 0.08f, i ? 0.7f : -0.6f); add_tone(t, at + 0.5f, 0.08f, 0.6f, 390, 345, 0.2f, 0.09f, i ? 0.7f : -0.6f); }
        echo_space(t, 1.8f, 0.5f, 0.25f, 0.9f);
        break;
    case DAY:
        add_bed(t, LOW, 320, 0.5f, 0.7f, 0.22f, 0.5f, 6, 181); add_bed(t, BAND, 1700, 0.4f, 0.6f, 0.06f, 0.7f, 7, 182);
        for (int i = 0; i < 6; i++) bird(t, R(0, length), R(2200, 3900), R(0.03f, 0.1f), R(-0.9f, 0.9f));
        for (int i = 0; i < 2; i++) add_bed(t, BAND, 5200 + 900 * (float)i, 0.02f, 14, 0.035f, 0.95f, 5 + i, 183 + (u32)i); /* insects */
        echo_space(t, 1.4f, 0.5f, 0.25f, 0.9f);
        break;
    case MARSH:
        add_bed(t, LOW, 260, 0.4f, 0.7f, 0.22f, 0.4f, 6, 191); add_bed(t, BAND, 4700, 0.03f, 10, 0.07f, 0.8f, 9, 192);
        for (int i = 0; i < 9; i++) { /* frogs */
            const float at = R(0, length), f = R(110, 210), pan = R(-0.9f, 0.9f), a = R(0.05f, 0.16f);
            const int croaks = 2 + (int)rng_below(&t->r, 3);
            for (int c = 0; c < croaks; c++) for (int k = 0; k < 7; k++) add_modes(t, at + 0.36f * (float)c + 0.022f * (float)k, MODES({ 1, 0.5f, 0.02f }, { 4.1f, 1, 0.018f }, { 9.3f, 0.6f, 0.014f }), f, a * (0.5f + 0.08f * (float)k), 1, pan);
        }
        for (int i = 0; i < 26; i++) { const float f = R(180, 600), at = R(0, length), pan = R(-0.8f, 0.8f); for (int k = 0; k < 3; k++) add_tone(t, at + 0.05f * (float)k, 0.004f, 0.045f, f * (1 + 0.1f * (float)k), f * 1.7f, 0.03f, R(0.03f, 0.13f), pan); }
        for (int i = 0; i < 4; i++) cricket(t, R(0, length), 3300, 4, 0.02f, R(-0.9f, 0.9f));
        echo_space(t, 1, 0.6f, 0.15f, 0.95f);
        break;
    case CAVE:
        for (int i = 0; i < 9; i++) { const float f = R(700, 1700), at = R(0, length), pan = R(-0.8f, 0.8f); add_tone(t, at, 0.001f, 0.06f, f, f * 1.35f, 0.03f, R(0.1f, 0.35f), pan); add_burst(t, at, 0.0005f, 0.01f, HIGH, 2500, 2500, 0.7f, 0.08f, pan); }
        echo_space(t, 3.2f, 0.35f, 0.6f, 0.7f);
        add_bed(t, LOW, 110, 0.4f, 1.2f, 1, 0.5f, 5, 201); add_bed(t, BAND, 230, 0.3f, 5, 0.22f, 0.7f, 4, 202); add_hum(t, 55, 3, 1, 0, 0.04f, 0.6f, 203);
        break;
    default: break;
    }
}

static void music(track *t, int p, int variant) {
    (void)variant;
    (p == 0 ? music_day : p == 1 ? music_night : p == 2 ? music_danger : music_menu)(t);
}

/* --- table --- */

/* level is the loudness to reach when played at volume 1 */
typedef struct entry { const char *name; void (*make)(track *, int, int); int param; u8 variants, channels, loop; float seconds, rate, level; } entry;
#define ONE(name, fn, param, variants, seconds, level) { name, fn, param, variants, 1, 0, seconds, 48000, level }
#define NOISE(name, param, channels, seconds, rate, level) { name "_loop", place, param, 1, channels, 1, seconds, rate, level }
static const entry g_entries[] = {
    { "music_menu_loop", music, 3, 1, 2, 1, 56, 24000, 0.09f }, { "music_day_loop", music, 0, 1, 2, 1, 60, 24000, 0.07f },
    { "music_night_loop", music, 1, 1, 2, 1, 60, 24000, 0.06f }, { "music_danger_loop", music, 2, 1, 2, 1, 32, 24000, 0.1f },
    NOISE("wind", WIND, 2, 12, 24000, 0.06f), NOISE("storm", STORM, 2, 12, 24000, 0.12f), NOISE("rain", RAIN, 2, 8, 32000, 0.07f), NOISE("rain_roof", RAIN_ROOF, 2, 8, 24000, 0.07f),
    NOISE("dust", DUST, 2, 12, 24000, 0.11f), NOISE("blizzard", BLIZZARD, 2, 12, 24000, 0.12f), NOISE("sea", SEA, 2, 14, 24000, 0.07f),
    NOISE("night", NIGHT, 2, 14, 24000, 0.035f), NOISE("day", DAY, 2, 14, 24000, 0.035f), NOISE("marsh", MARSH, 2, 14, 24000, 0.045f), NOISE("cave", CAVE, 2, 14, 24000, 0.05f),
    NOISE("campfire", CAMPFIRE, 1, 9, 32000, 0.1f), NOISE("forge", FORGE, 1, 8.4f, 32000, 0.13f), NOISE("machine", MACHINE, 1, 4.8f, 32000, 0.12f), NOISE("generator", GENERATOR, 1, 5, 32000, 0.16f),
    NOISE("wind_turbine", TURBINE, 1, 9, 24000, 0.1f), NOISE("pump", PUMP, 1, 4, 32000, 0.1f), NOISE("electric_hum", ELECTRIC, 1, 4, 32000, 0.05f), NOISE("drone_hum", DRONE_HUM, 1, 4, 32000, 0.11f),
    NOISE("flame", FLAME, 1, 4, 32000, 0.2f), NOISE("alarm", ALARM, 1, 2, 32000, 0.18f), NOISE("craft", CRAFT, 1, 4.2f, 48000, 0.08f),
#define STEP(name, s) ONE("footstep_" name, footstep, s, 5, 0.45f, 0.055f)
    STEP("sand", SAND), STEP("dirt", DIRT), STEP("grass", GRASS), STEP("rock", ROCK), STEP("snow", SNOW), STEP("mud", MUD), STEP("metal", METAL), STEP("wood", WOOD), STEP("water", WATER),
    ONE("jump", whoosh, 1, 3, 0.3f, 0.05f), ONE("land", land, 0, 3, 0.4f, 0.12f), ONE("splash", splash, 0, 3, 1.1f, 0.14f), ONE("swim", splash, 1, 4, 0.95f, 0.07f), ONE("swing", whoosh, 0, 4, 0.32f, 0.08f),
    ONE("hit_wood", hit, WOOD, 4, 0.35f, 0.16f), ONE("hit_stone", hit, STONE, 4, 0.4f, 0.16f), ONE("hit_metal", hit, METAL, 4, 0.7f, 0.15f), ONE("hit_flesh", hit, FLESH, 4, 0.3f, 0.18f), ONE("hit_dirt", hit, DIRT, 4, 0.4f, 0.14f), ONE("hit_plant", hit, DIRT, 4, 0.3f, 0.08f),
    ONE("chop", chop, 0, 5, 0.4f, 0.18f), ONE("mine", mine, 0, 5, 0.6f, 0.17f), ONE("tree_fall", tree_fall, 0, 2, 3.4f, 0.25f), ONE("rock_break", rock_break, 0, 3, 1.3f, 0.22f),
    ONE("pickup", mechanic, PICKUP, 3, 0.25f, 0.07f), ONE("drop", mechanic, DROP, 3, 0.3f, 0.09f), ONE("craft_done", interface, UI_CRAFTED, 1, 1, 0.08f), ONE("craft_fail", interface, UI_CRAFT_FAIL, 1, 0.6f, 0.08f),
    ONE("build_place", mechanic, PLACE, 3, 0.55f, 0.17f), ONE("build_place_metal", hit, METAL, 3, 0.7f, 0.15f), ONE("build_place_stone", hit, STONE, 3, 0.4f, 0.17f),
    ONE("build_remove", mechanic, REMOVE, 3, 0.65f, 0.15f), ONE("build_collapse", collapse, 0, 3, 3, 0.28f),
    ONE("door_open", mechanic, DOOR_OPEN, 2, 0.95f, 0.1f), ONE("door_close", mechanic, DOOR_CLOSE, 2, 0.75f, 0.13f),
    ONE("door_metal_open", mechanic, DOOR_OPEN, 2, 0.95f, 0.1f), ONE("door_metal_close", hit, METAL, 2, 0.7f, 0.13f), ONE("switch", mechanic, SWITCH, 2, 0.15f, 0.08f), ONE("link", mechanic, LINK, 1, 0.4f, 0.08f),
    ONE("eat", eat, 0, 3, 0.85f, 0.08f), ONE("drink", drink, 0, 2, 1, 0.08f), ONE("heal", interface, UI_HEAL, 1, 1.2f, 0.07f), ONE("equip", mechanic, EQUIP, 3, 0.35f, 0.07f), ONE("item_break", mechanic, ITEM_BREAK, 2, 0.6f, 0.14f),
    ONE("research_done", interface, UI_RESEARCH, 1, 3, 0.1f), ONE("skill_up", interface, UI_SKILL, 1, 2, 0.09f), ONE("ui_open", interface, UI_OPEN, 1, 0.4f, 0.05f), ONE("ui_close", interface, UI_CLOSE, 1, 0.35f, 0.05f),
    ONE("ui_click", interface, UI_CLICK, 1, 0.08f, 0.05f), ONE("ui_hover", interface, UI_HOVER, 1, 0.06f, 0.018f), ONE("ui_error", interface, UI_ERROR, 1, 0.35f, 0.07f), ONE("message", interface, UI_MESSAGE, 1, 0.9f, 0.06f),
    ONE("bow_draw", mechanic, BOW_DRAW, 2, 0.8f, 0.06f), ONE("bow_release", mechanic, BOW_RELEASE, 3, 0.35f, 0.14f), ONE("arrow_hit", mechanic, ARROW_HIT, 3, 0.3f, 0.15f),
    ONE("shot_pistol", shot, 0, 3, 1.2f, 0.36f), ONE("shot_rifle", shot, 1, 3, 1.7f, 0.42f), ONE("shot_shotgun", shot, 2, 3, 1.8f, 0.45f), ONE("shot_sniper", shot, 3, 3, 2.6f, 0.48f),
    ONE("dry_fire", mechanic, DRY_FIRE, 1, 0.12f, 0.09f), ONE("reload", mechanic, RELOAD, 1, 1.15f, 0.11f), ONE("laser", laser, 0, 3, 0.5f, 0.25f), ONE("plasma", plasma, 0, 3, 0.9f, 0.32f),
    ONE("coilgun", coilgun, 0, 3, 1.5f, 0.42f), ONE("tesla", tesla, 0, 3, 0.8f, 0.3f), ONE("explosion", explosion, 0, 3, 3.2f, 0.5f), ONE("ricochet", ricochet, 0, 4, 0.55f, 0.12f), ONE("turret", turret, 0, 3, 0.7f, 0.34f),
    ONE("wolf_howl", throat, HOWL, 2, 5, 0.2f), ONE("wolf_growl", throat, W_GROWL, 3, 1.6f, 0.18f), ONE("wolf_attack", throat, W_ATTACK, 3, 0.45f, 0.24f), ONE("wolf_die", throat, W_DIE, 2, 1.7f, 0.2f),
    ONE("boar_grunt", throat, GRUNT, 4, 0.7f, 0.15f), ONE("boar_attack", throat, B_ATTACK, 3, 0.95f, 0.22f), ONE("boar_die", throat, B_DIE, 2, 1.5f, 0.22f), ONE("deer_call", throat, D_CALL, 3, 1.6f, 0.13f), ONE("deer_die", throat, D_DIE, 2, 1.1f, 0.17f),
    ONE("bear_roar", throat, ROAR, 3, 3, 0.32f), ONE("bear_attack", throat, BE_ATTACK, 3, 0.75f, 0.3f), ONE("bear_die", throat, BE_DIE, 2, 2.8f, 0.28f),
    ONE("crawler_hiss", crawler, 0, 3, 0.9f, 0.13f), ONE("crawler_attack", crawler, 1, 3, 0.42f, 0.18f), ONE("crawler_die", crawler, 2, 2, 1.2f, 0.17f),
    ONE("mutant_moan", throat, MOAN, 4, 2.8f, 0.18f), ONE("mutant_attack", throat, M_ATTACK, 3, 0.7f, 0.26f), ONE("mutant_die", throat, M_DIE, 2, 2.4f, 0.22f),
    ONE("human_shout", throat, SHOUT, 4, 1.1f, 0.2f), ONE("human_attack", throat, H_ATTACK, 4, 0.4f, 0.18f), ONE("human_die", throat, H_DIE, 3, 1.35f, 0.2f),
    ONE("drone_alert", drone, DRONE_ALERT, 1, 0.8f, 0.14f), ONE("drone_shoot", drone, DRONE_SHOOT, 3, 0.45f, 0.24f), ONE("drone_die", drone, DRONE_DIE, 2, 2, 0.25f),
    ONE("raid_horn", signal_sound, RAID_HORN, 1, 5.6f, 0.25f), ONE("heartbeat", signal_sound, HEARTBEAT, 1, 0.55f, 0.1f), ONE("breath_cold", signal_sound, BREATH, 2, 1.8f, 0.06f), ONE("cough", throat, COUGH, 3, 0.65f, 0.14f),
    ONE("hurt", throat, HURT, 4, 0.35f, 0.16f), ONE("death", throat, DEATH, 1, 2, 0.18f), ONE("geiger", signal_sound, GEIGER, 6, 0.26f, 0.07f),
    { "thunder", signal_sound, THUNDER, 3, 2, 0, 6, 32000, 0.4f },
};

int synth_count(void) { return (int)COUNT(g_entries); }
synth_info synth_get(int index) { return (synth_info){ g_entries[index].name, g_entries[index].variants }; }

static int make(sound_data *out, const entry *e, int variant) {
    const u32 frames = (u32)(e->seconds * e->rate);
    float *mem = calloc((size_t)frames * 2, sizeof *mem), *both = e->channels == 2 ? malloc((size_t)frames * 2 * sizeof *mem) : 0;
    if (!mem || (e->channels == 2 && !both)) { free(mem); free(both); return -1; }
    track t = { { mem, mem + frames }, (int)frames, e->channels, e->loop, e->rate, rng_seed(hash_str(e->name) + (u32)variant * 7919u) };
    e->make(&t, e->param, variant);
    if (!e->loop) {
        filter_track(&t, HIGH, 28, 0.7f); /* no DC, no inaudible rumble */
        /* Silence at the end only costs memory and a voice */
        float peak = 0;
        for (int c = 0; c < t.ch; c++) for (int i = 0; i < t.n; i++) peak = maxf(peak, fabsf(t.x[c][i]));
        int last = t.n - 1;
        while (last > 256 && fabsf(t.x[0][last]) < peak * 0.001f && fabsf(t.x[t.ch - 1][last]) < peak * 0.001f) last--;
        t.n = last + 1;
        fade_edges(&t, 0.0004f, minf(0.25f * (float)t.n / t.sr, 0.2f));
    } else filter_track(&t, HIGH, 22, 0.7f);
    float peak = 1e-6f;
    for (int c = 0; c < t.ch; c++) for (int i = 0; i < t.n; i++) peak = maxf(peak, fabsf(t.x[c][i]));
    const float level = minf(e->level / maxf(loudness(&t), 1e-6f), 1 / peak);
    if (both) for (int i = 0; i < t.n; i++) { both[2 * i] = t.x[0][i]; both[2 * i + 1] = t.x[1][i]; }
    const int result = sound_pack(out, both ? both : mem, (u32)t.n, t.ch, (u32)e->rate, e->loop, level);
    free(mem);
    free(both);
    return result;
}

typedef struct work { sound_data *out; const u8 *skip; _Atomic int next, failed; } work;

static void *worker(void *arg) {
    work *w = arg;
    for (;;) {
        /* Jobs run in table order, which has the expensive ones first */
        int job = atomic_fetch_add(&w->next, 1), slot = job, i = 0;
        while (i < synth_count() && job >= g_entries[i].variants) job -= g_entries[i++].variants;
        if (i == synth_count()) return 0;
        if (w->skip && w->skip[i]) { w->out[slot] = (sound_data){ 0 }; continue; }
        if (make(&w->out[slot], &g_entries[i], job)) atomic_store(&w->failed, 1);
    }
}

int synth_all(sound_data *out, const u8 *skip) {
    work w = { .out = out, .skip = skip };
    pthread_t threads[15];
    int n = 0;
    const int want = clampi((int)sysconf(_SC_NPROCESSORS_ONLN) - 1, 0, (int)COUNT(threads));
    while (n < want && !pthread_create(&threads[n], 0, worker, &w)) n++;
    worker(&w);
    while (n) pthread_join(threads[--n], 0);
    return w.failed ? -1 : 0;
}
