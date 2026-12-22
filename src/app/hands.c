#include <stdio.h>
#include "app/hands.h"

/* Everything happens in camera space at full size: x right, y up, -z ahead. It is drawn shrunk towards
   the eye, which looks the same and keeps the hands out of walls. */
static const float NEAR = 0.5f;

/* --- transforms --- */
typedef struct frame { vec3 p; quat q; } frame;
static const quat NO_TURN = { 0, 0, 0, 1 };
static frame at(float x, float y, float z) { return (frame){ { x, y, z }, NO_TURN }; }
static quat inverse(quat q) { return (quat){ -q.x, -q.y, -q.z, q.w }; }
static frame mul(frame a, frame b) { return (frame){ v3_add(a.p, quat_rotate(a.q, b.p)), quat_mul(a.q, b.q) }; }
static frame inv(frame a) { const quat q = inverse(a.q); return (frame){ v3_mul(quat_rotate(q, a.p), -1), q }; }
static quat blend(quat a, quat b, float t) {
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -t : t, r = 1 - t;
    const quat q = { a.x * r + b.x * s, a.y * r + b.y * s, a.z * r + b.z * s, a.w * r + b.w * s };
    const float l = 1 / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w + 1e-12f);
    return (quat){ q.x * l, q.y * l, q.z * l, q.w * l };
}
static frame mix(frame a, frame b, float t) { return (frame){ v3_lerp(a.p, b.p, t), blend(a.q, b.q, t) }; }
/* Degrees: up, left and counter-clockwise are positive */
static quat turn(float pitch, float yaw, float roll) {
    const float k = PI_F / 180;
    return quat_mul(quat_mul(quat_axis(v3(0, 1, 0), yaw * k), quat_axis(v3(1, 0, 0), pitch * k)), quat_axis(v3(0, 0, 1), roll * k));
}
static quat from_axes(vec3 x, vec3 y, vec3 z) {
    const float t = x.x + y.y + z.z;
    quat q;
    if (t > 0) { const float s = 0.5f / sqrtf(t + 1); q = (quat){ (y.z - z.y) * s, (z.x - x.z) * s, (x.y - y.x) * s, 0.25f / s }; }
    else if (x.x > y.y && x.x > z.z) { const float s = 2 * sqrtf(1 + x.x - y.y - z.z); q = (quat){ 0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s }; }
    else if (y.y > z.z) { const float s = 2 * sqrtf(1 + y.y - x.x - z.z); q = (quat){ (y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s }; }
    else { const float s = 2 * sqrtf(1 + z.z - x.x - y.y); q = (quat){ (z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s }; }
    return q;
}
static vec3 beside(vec3 v, vec3 dir) { return v3_mad(v, dir, -v3_dot(v, dir)); }

/* --- how things are held --- */
typedef enum style { HOLD_NOTHING, HOLD_CARRY, HOLD_STICK, HOLD_HAFT, HOLD_HEAVY, HOLD_BLADE, HOLD_KNIFE, HOLD_SPEAR, HOLD_TORCH, HOLD_LAMP, HOLD_POWER, HOLD_PISTOL,
                     HOLD_LONG, HOLD_HIP, HOLD_BOW, HOLD_THROW, HOLD_COUNT } style;
typedef struct place { vec3 p, r; } place;                  /* metres and degrees (pitch, yaw, roll) */
static frame place_frame(place a) { return (frame){ a.p, turn(a.r.x, a.r.y, a.r.z) }; }

/* rest: where the grip is. run: added while sprinting. The blow: drawn back, at the hit and after it, relative to rest. */
static const struct { place rest, run, back, hit, after; const char *right; } styles[HOLD_COUNT] = {
    [HOLD_NOTHING] = { { { 0.20f, -0.44f, -0.30f }, { 0, 6, 0 } }, { { 0 }, { 0 } }, { { 0.02f, 0.18f, 0.06f }, { 12, -10, -10 } }, { { -0.16f, 0.27f, -0.32f }, { 0, 8, 30 } }, { { -0.17f, 0.16f, -0.18f }, { -8, 16, 30 } }, "grip_fist" },
    [HOLD_CARRY] = { { { 0.20f, -0.20f, -0.46f }, { 4, 16, -4 } }, { { 0, -0.04f, 0.05f }, { -4, 14, 0 } }, { { 0.03f, 0.08f, 0.10f }, { 20, 0, 0 } }, { { -0.08f, 0.02f, -0.16f }, { -20, 0, 0 } }, { { -0.09f, -0.08f, -0.05f }, { -26, 8, 0 } }, "grip_wide" },
    [HOLD_STICK] = { { { 0.23f, -0.22f, -0.46f }, { 30, 18, -10 } }, { { -0.02f, -0.05f, 0.05f }, { -6, 16, 0 } }, { { 0.04f, 0.14f, 0.10f }, { 40, -10, -8 } }, { { -0.15f, 0.03f, -0.16f }, { -45, 10, 14 } }, { { -0.22f, -0.12f, -0.06f }, { -62, 20, 20 } }, "grip_haft" },
    [HOLD_HAFT] = { { { 0.23f, -0.23f, -0.46f }, { 52, 14, -12 } }, { { -0.03f, -0.05f, 0.06f }, { 10, 14, -6 } }, { { 0.06f, 0.18f, 0.13f }, { 46, -12, -8 } }, { { -0.17f, 0.05f, -0.15f }, { -60, 6, 16 } }, { { -0.25f, -0.13f, -0.05f }, { -84, 18, 24 } }, "grip_haft" },
    [HOLD_HEAVY] = { { { 0.24f, -0.34f, -0.40f }, { 48, 26, -6 } }, { { -0.04f, -0.05f, 0.06f }, { 8, 16, 0 } }, { { 0.02f, 0.26f, 0.15f }, { 44, -24, -6 } }, { { -0.13f, 0.06f, -0.16f }, { -52, -14, 8 } }, { { -0.17f, -0.10f, -0.06f }, { -72, -4, 12 } }, "grip_haft" },
    [HOLD_BLADE] = { { { 0.23f, -0.24f, -0.44f }, { 46, 16, -14 } }, { { -0.03f, -0.05f, 0.06f }, { 10, 16, -6 } }, { { 0.13f, 0.15f, 0.09f }, { 22, -58, -44 } }, { { -0.16f, 0.07f, -0.17f }, { -42, 16, 62 } }, { { -0.42f, -0.08f, -0.01f }, { -58, 74, 78 } }, "grip_haft" },
    [HOLD_KNIFE] = { { { 0.19f, -0.19f, -0.46f }, { 24, 22, -14 } }, { { -0.02f, -0.05f, 0.05f }, { 8, 16, 0 } }, { { 0.08f, 0.10f, 0.12f }, { 26, -40, -30 } }, { { -0.14f, 0.05f, -0.20f }, { -26, 8, 46 } }, { { -0.30f, -0.07f, -0.05f }, { -36, 56, 60 } }, "grip_haft" },
    [HOLD_SPEAR] = { { { 0.20f, -0.21f, -0.26f }, { 7, 7, 0 } }, { { -0.02f, -0.04f, 0.04f }, { 20, 22, 0 } }, { { 0.04f, 0.05f, 0.20f }, { -2, -2, 0 } }, { { -0.10f, 0.05f, -0.34f }, { -5, -5, 0 } }, { { -0.09f, 0.03f, -0.26f }, { -7, -4, 4 } }, "grip_haft" },
    [HOLD_TORCH] = { { { 0.25f, -0.24f, -0.50f }, { 66, 4, -10 } }, { { -0.02f, -0.02f, 0.04f }, { -6, 10, 0 } }, { { 0.06f, 0.15f, 0.12f }, { 30, -12, -10 } }, { { -0.18f, 0.05f, -0.16f }, { -66, 8, 20 } }, { { -0.25f, -0.10f, -0.05f }, { -82, 20, 24 } }, "grip_haft" },
    [HOLD_LAMP] = { { { 0.20f, -0.19f, -0.44f }, { 0, 3, 0 } }, { { -0.02f, -0.03f, 0.04f }, { 4, 18, 0 } }, { { 0.05f, 0.14f, 0.12f }, { 46, -10, -8 } }, { { -0.14f, 0.05f, -0.16f }, { -24, 8, 14 } }, { { -0.20f, -0.08f, -0.05f }, { -36, 18, 20 } }, "grip_thick" },
    [HOLD_POWER] = { { { 0.18f, -0.24f, -0.40f }, { 2, 8, 0 } }, { { -0.02f, -0.05f, 0.05f }, { -8, 22, 0 } }, { { 0, 0.01f, 0.02f }, { 2, 0, 0 } }, { { -0.05f, 0.03f, -0.10f }, { -1, -2, 0 } }, { { -0.04f, 0.02f, -0.07f }, { -1, -1, 0 } }, "grip_pistol" },
    [HOLD_PISTOL] = { { { 0.15f, -0.16f, -0.50f }, { 1, 3, -2 } }, { { 0.02f, -0.05f, 0.07f }, { 26, 18, 0 } }, { { 0.03f, 0.05f, 0.06f }, { 20, 0, 0 } }, { { -0.08f, 0.02f, -0.12f }, { -20, 0, 0 } }, { { -0.09f, -0.02f, -0.06f }, { -20, 0, 0 } }, "grip_pistol" },
    [HOLD_LONG] = { { { 0.14f, -0.175f, -0.34f }, { 1, 3, -2 } }, { { -0.03f, -0.05f, 0.05f }, { -14, 40, 12 } }, { { 0.02f, 0.02f, 0.06f }, { 5, 10, 0 } }, { { -0.04f, 0.02f, -0.16f }, { 0, -4, 0 } }, { { -0.04f, 0, -0.10f }, { 0, 0, 0 } }, "grip_pistol" },
    [HOLD_HIP] = { { { 0.18f, -0.26f, -0.32f }, { 3, 5, 0 } }, { { -0.03f, -0.04f, 0.05f }, { -12, 34, 8 } }, { { 0.02f, 0.02f, 0.06f }, { 5, 10, 0 } }, { { -0.04f, 0.02f, -0.16f }, { 0, -4, 0 } }, { { -0.04f, 0, -0.10f }, { 0, 0, 0 } }, "grip_pistol" },
    [HOLD_BOW] = { { { -0.10f, -0.15f, -0.52f }, { 2, -10, 34 } }, { { 0.02f, -0.07f, 0.10f }, { -26, -26, 20 } }, { { 0 }, { 0 } }, { { 0 }, { 0 } }, { { 0 }, { 0 } }, "grip_bow" },
    [HOLD_THROW] = { { { 0.21f, -0.19f, -0.46f }, { 8, 12, -6 } }, { { -0.01f, -0.05f, 0.05f }, { 0, 16, 0 } }, { { 0.06f, 0.24f, 0.24f }, { 62, -8, -14 } }, { { -0.12f, 0.10f, -0.24f }, { -40, 6, 10 } }, { { -0.22f, -0.14f, -0.10f }, { -80, 14, 20 } }, "grip_wide" },
};

typedef enum reload_kind { RELOAD_MAGAZINE, RELOAD_ROUNDS, RELOAD_BREECH } reload_kind;
/* Models that need more than their style. Points are in the item's space. */
typedef struct thing {
    const char *model; style style;
    const char *left; vec3 left_at, left_turn;              /* where and how the second hand holds it */
    float sight;                                            /* height of the line of sight above the grip, 0 = as it is */
    float kick;                                             /* recoil, 1 = a rifle */
    reload_kind reload; vec3 port;                          /* where the second hand puts the ammunition */
    float travel;                                           /* of the bolt or slide, metres */
    const char *right;                                      /* instead of the style's */
    place rest;                                             /* added to the style's */
    vec3 tip, nock; float bend;                             /* the string's end and middle, how far the limbs go (radians) */
} thing;
#define FORE "grip_fore"
#define HAFT "grip_haft"
static const thing things[] = {
    { "tool_hatchet_stone", HOLD_HAFT }, { "tool_hatchet_metal", HOLD_HAFT }, { "tool_hammer", HOLD_HAFT }, { "tool_hammer_stone", HOLD_HAFT },
    { "tool_wrench", HOLD_HAFT }, { "tool_sickle", HOLD_BLADE }, { "tool_knife", HOLD_KNIFE }, { "tool_knife_stone", HOLD_KNIFE }, { "wpn_dagger_bone", HOLD_KNIFE },
    { "tool_pickaxe_stone", HOLD_HEAVY, HAFT, { 0, 0, -0.2f } }, { "tool_pickaxe_metal", HOLD_HEAVY, HAFT, { 0, 0, -0.22f } },
    { "tool_shovel", HOLD_HEAVY, HAFT, { 0, 0, -0.2f } }, { "tool_shovel_wood", HOLD_HEAVY, HAFT, { 0, 0, -0.2f } },
    { "tool_torch", HOLD_TORCH }, { "tool_flashlight", HOLD_LAMP }, { "tool_scanner", HOLD_LAMP, .right = "grip_pistol" },
    { "tool_drill", HOLD_POWER }, { "tool_chainsaw", HOLD_POWER, "grip_thick", { -0.094f, 0.03f, -0.2f }, { 90, 0, 0 }, .rest = { { 0.05f, -0.04f, -0.02f }, { 10, 5, 0 } } },
    { "wpn_club", HOLD_HAFT }, { "wpn_mace", HOLD_HAFT }, { "wpn_sword", HOLD_BLADE }, { "wpn_machete", HOLD_BLADE }, { "wpn_arc_blade", HOLD_BLADE },
    { "wpn_spear_stone", HOLD_SPEAR, HAFT, { 0, 0, -0.36f } }, { "wpn_spear_metal", HOLD_SPEAR, HAFT, { 0, 0, -0.36f } },
    { "wpn_sling", HOLD_THROW, .right = HAFT }, { "wpn_grenade", HOLD_THROW, .right = HAFT }, { "wpn_molotov", HOLD_THROW }, { "wpn_mine", HOLD_THROW },
    { "wpn_bow", HOLD_BOW, "grip_string", { 0, 0.03f, 0.176f }, .tip = { 0, 0.7f, 0.17212f }, .nock = { 0, 0, 0.17212f }, .bend = 0.3f },
    { "wpn_bow_compound", HOLD_BOW, "grip_string", { 0, 0.03f, 0.165f }, .tip = { 0, 0.5f, 0.16f }, .nock = { 0, 0, 0.16f }, .bend = 0.14f },
    { "wpn_crossbow", HOLD_LONG, FORE, { 0, 0.03f, -0.26f }, { 0, 0, 72 }, .sight = 0.0895f, .kick = 0.6f, .reload = RELOAD_BREECH, .port = { 0, 0.09f, -0.14f }, .tip = { 0.312f, 0.026f, -0.236f }, .nock = { 0, 0.0462f, -0.06f } },
    { "wpn_pipe_pistol", HOLD_PISTOL, .sight = 0.075f, .kick = 1.5f, .reload = RELOAD_BREECH, .port = { 0, 0.05f, 0.0f } },
    { "wpn_revolver", HOLD_PISTOL, .sight = 0.0745f, .kick = 1.5f, .reload = RELOAD_ROUNDS, .port = { -0.02f, 0.04f, -0.05f } },
    { "wpn_pistol", HOLD_PISTOL, .sight = 0.0597f, .kick = 0.9f, .port = { 0, -0.08f, 0.02f }, .travel = 0.035f },
    { "wpn_laser_pistol", HOLD_PISTOL, .sight = 0.0945f, .kick = 0.25f },
    { "wpn_smg", HOLD_LONG, FORE, { 0, 0.03f, -0.2f }, { 0, 0, 72 }, .sight = 0.0790f, .kick = 0.45f, .port = { 0, -0.03f, -0.1f }, .travel = 0.03f },
    { "wpn_rifle_auto", HOLD_LONG, FORE, { 0, 0.055f, -0.33f }, { 0, 0, 72 }, .sight = 0.1265f, .kick = 0.6f, .port = { 0, -0.03f, -0.1f }, .travel = 0.05f },
    { "wpn_rifle_bolt", HOLD_LONG, FORE, { 0, 0.03f, -0.36f }, { 0, 0, 72 }, .sight = 0.1f, .kick = 1.6f, .reload = RELOAD_ROUNDS, .port = { 0, 0.07f, -0.1f }, .travel = 0.07f },
    { "wpn_sniper", HOLD_LONG, FORE, { 0, 0.03f, -0.36f }, { 0, 0, 72 }, .sight = 0.1130f, .kick = 1.9f, .port = { 0, 0, -0.1f }, .travel = 0.07f },
    { "wpn_shotgun", HOLD_LONG, FORE, { 0, 0.02f, -0.36f }, { 0, 0, 72 }, .sight = 0.0735f, .kick = 2.0f, .reload = RELOAD_ROUNDS, .port = { 0, 0, -0.13f }, .travel = 0.08f },
    { "wpn_flamethrower", HOLD_HIP, FORE, { 0, 0.04f, -0.3f }, { 0, 0, 72 }, .kick = 0.08f, .port = { 0, -0.05f, -0.1f } },
    { "wpn_launcher", HOLD_HIP, FORE, { 0, 0.05f, -0.26f }, { 0, 0, 72 }, .sight = 0.16f, .kick = 2.4f, .reload = RELOAD_BREECH, .port = { 0, 0.05f, -0.3f } },
    { "wpn_coilgun", HOLD_LONG, FORE, { 0, 0.04f, -0.32f }, { 0, 0, 72 }, .sight = 0.14f, .kick = 0.9f },
    { "wpn_laser_rifle", HOLD_LONG, FORE, { 0, 0.04f, -0.32f }, { 0, 0, 72 }, .sight = 0.1380f, .kick = 0.2f },
    { "wpn_plasma_rifle", HOLD_LONG, FORE, { 0, 0.03f, -0.28f }, { 0, 0, 72 }, .sight = 0.15f, .kick = 0.7f },
    { "wpn_tesla", HOLD_HIP, FORE, { 0, 0.03f, -0.28f }, { 0, 0, 72 }, .kick = 0.12f },
    { "wpn_railgun", HOLD_LONG, FORE, { 0, 0.03f, -0.34f }, { 0, 0, 72 }, .sight = 0.1600f, .kick = 2.2f, .port = { 0, 0, 0.1f } },
};

/* --- state --- */
/* A damped spring: x follows its target with some lag and overshoot */
typedef struct spring { float x, v; } spring;
static void pull(spring *s, float to, float stiff, float damp, float dt) {
    for (int i = 0; i < 4; i++) { s->v += ((to - s->x) * stiff - s->v * damp) * dt * 0.25f; s->x += s->v * dt * 0.25f; }
}
static struct {
    rig arms, sleeve, glove, held;
    int sleeve_model, glove_model;
    int item, want;                                         /* what is shown and what should be */
    thing thing; frame inside; float size;                  /* inside: the model within the grip */
    int skeleton, held_bones;
    float up;                                               /* 0 out of sight, 1 raised */
    int shots;
    float swing, contact, period; int thrown;               /* seconds since the blow began */
    float fired, reload, spoon;                             /* seconds since the last shot; length of the reload; aim 0..1 */
    float aim, run, calm, draw, fetch, busy;
    spring sway_x, sway_y, roll, recoil, climb, drop, jolt, side;
    float yaw, pitch;
    frame left, right; int settled;
    vec3 tip; int tip_shown;
    bone_pose bind[MAX_BONES_PER_RIG];
    int root, bone_l[5], bone_r[5];                         /* upper arm, lower arm, twist, hand, grip */
} h;

void hands_hide(void) {
    rig_free(&h.arms); rig_free(&h.sleeve); rig_free(&h.glove); rig_free(&h.held);
    h.item = NONE16; h.up = 0; h.sleeve_model = h.glove_model = -1; h.tip_shown = 0; h.settled = 0;
    h.swing = h.fired = 10;
}
void hands_reset(void) {
    memset(&h, 0, sizeof h);
    h.arms.slot = h.sleeve.slot = h.glove.slot = h.held.slot = -1;
    hands_hide();
}

void hands_event(const sim *s, const sim_event *e) {
    if (e->who != g.me && e->who != NOBODY) return;         /* these are one's own hands: what others do moves theirs */
    switch ((event_kind)e->kind) {
    case EV_SWING:
        h.swing = 0; h.thrown = e->value > 0; h.period = maxf(s->players[g.me].swing, 0.2f);
        h.contact = h.thrown ? 0.07f : minf(h.period * 0.3f, 0.25f);
        break;
    case EV_SHOT: case EV_BEAM:
        if (e->index != NONE32) break;
        h.fired = 0; h.shots = (h.shots + 1) % 6;
        if (h.thing.style == HOLD_BOW) { h.fetch = 1; h.jolt.v += 1.2f; break; }
        h.recoil.v += 1.5f * h.thing.kick; h.climb.v += 95 * h.thing.kick;
        h.side.v += 40 * h.thing.kick * sinf(g.time * 57);
        break;
    case EV_RELOAD: h.reload = maxf(e->value, 0.1f); break;
    case EV_HIT_NODE: case EV_HIT_CREATURE: case EV_HIT_PIECE: case EV_HIT_GROUND:
        /* The tool stops dead in what it hits */
        if (fabsf(h.swing - h.contact) < 0.09f && !h.thrown) { h.jolt.v += e->kind == EV_HIT_CREATURE ? 1.0f : 2.2f; h.climb.v += 120; }
        break;
    default: break;
    }
}

int hands_tip(vec3 *out) { *out = h.tip; return h.tip_shown; }

/* --- what is in the hand --- */
static void take(const sim *s, int item) {
    rig_free(&h.held);
    h.item = item;
    h.thing = (thing){ .style = HOLD_NOTHING };
    h.inside = at(0, 0, 0); h.size = 1;
    if (item == NONE16) return;
    const item_def *d = &s->c->items[item];
    const int model = d->model < MAX_MODELS ? g_assets.model_of[d->model] : NONE16;
    if (model == NONE16) return;
    rig_create(&h.held, model, TINT_INDOOR);
    const pak_model *m = &g_assets.models[model];
    for (size_t i = 0; i < COUNT(things); i++) if (!strcmp(things[i].model, m->name)) { h.thing = things[i]; return; }
    /* Anything else: long things like a stick, the rest between thumb and fingers */
    const vec3 lo = { m->bounds_min[0], m->bounds_min[1], m->bounds_min[2] }, hi = { m->bounds_max[0], m->bounds_max[1], m->bounds_max[2] };
    const vec3 half = v3_mul(v3_sub(hi, lo), 0.5f), mid = v3_lerp(lo, hi, 0.5f);
    const float x = half.x, y = half.y, z = half.z, longest = maxf(x, maxf(y, z));
    const float second = maxf(minf(x, y), minf(maxf(x, y), z));
    if (longest > second * 3.2f) {
        h.thing.style = HOLD_STICK;
        h.size = minf(minf(0.3f / longest, 0.036f / maxf(second, 0.001f)), 1);
        const quat q = longest == z ? NO_TURN : longest == x ? quat_axis(v3(0, 1, 0), PI_F * 0.5f) : quat_axis(v3(1, 0, 0), -PI_F * 0.5f);
        h.inside = (frame){ v3_mul(quat_rotate(q, mid), -h.size), q };
        h.inside.p.z -= 0.1f * minf(1, longest * h.size / 0.3f);
    } else {
        h.thing.style = HOLD_CARRY;
        /* The narrow side goes into the hand */
        const int sideways = z < x;
        const quat q = sideways ? quat_axis(v3(0, 1, 0), PI_F * 0.5f) : NO_TURN;
        const float wide = sideways ? z : x;
        h.size = minf(minf(0.12f / longest, 0.046f / maxf(wide, 0.001f)), 1);
        h.inside = (frame){ v3_mul(quat_rotate(q, mid), -h.size), q };
        h.inside.p.x += 0.036f - wide * h.size;
    }
}

static void dress(const player *p, const content *c) {
    static const struct { const char *worn, *arms; } sleeves[] = { { "wear_coat", "arms_sleeve_coat" }, { "wear_hazmat", "arms_sleeve_hazmat" }, { "wear_exosuit", "arms_sleeve_exo" } };
    const char *sleeve = "arms_sleeve_shirt", *glove = 0;
    for (int i = 0; i < WEAR_COUNT; i++) {
        if (stack_empty(&p->worn[i])) continue;
        const int m = c->items[p->worn[i].item].model;
        if (m >= c->model_count) continue;
        const char *id = c->models[m].id;
        for (size_t k = 0; k < COUNT(sleeves); k++) if (!strcmp(id, sleeves[k].worn)) sleeve = sleeves[k].arms;
        if (!strcmp(id, "wear_gloves")) glove = "arms_gloves"; else if (!strcmp(id, "wear_gauntlets")) glove = "arms_gauntlets";
    }
    const int want = assets_model(sleeve), hand = glove ? assets_model(glove) : -1;
    if (want != h.sleeve_model) { rig_free(&h.sleeve); h.sleeve_model = want; if (want >= 0) rig_create(&h.sleeve, want, TINT_INDOOR); }
    if (hand != h.glove_model) { rig_free(&h.glove); h.glove_model = hand; if (hand >= 0) rig_create(&h.glove, hand, TINT_INDOOR); }
}

static int prepare(void) {
    if (h.arms.v.count) return 1;
    const int model = assets_model("arms_first_person");
    if (model < 0) return 0;
    rig_create(&h.arms, model, TINT_INDOOR);
    h.skeleton = g_assets.models[model].skeleton;
    if (h.skeleton < 0) return 0;
    pose_sample(h.skeleton, 0, 0, h.bind);
    static const char *const names[] = { "upper_arm", "lower_arm", "twist", "hand", "grip" };
    for (int i = 0; i < 5; i++) for (int right = 0; right < 2; right++) {
        char name[24];
        snprintf(name, sizeof name, "%s_%c", names[i], right ? 'r' : 'l');
        (right ? h.bone_r : h.bone_l)[i] = maxi(skeleton_bone(h.skeleton, name), 0);
    }
    return 1;
}

/* --- arms --- */
/* The bones of one hand from the pose of a clip */
static void fingers(bone_pose *local, const bone_pose *clip, int right, float t) {
    const int first = (right ? h.bone_r : h.bone_l)[3] + 1, last = (right ? h.bone_r : h.bone_l)[4];
    for (int i = first; i < last; i++) local[i].rot = blend(local[i].rot, clip[i].rot, t);
}

/* Bends an arm so that its hand gets to `hand`, given in camera space */
static void reach(bone_pose *local, int right, frame hand) {
    const int *b = right ? h.bone_r : h.bone_l;
    const vec3 to_elbow = h.bind[b[1]].pos, to_twist = h.bind[b[2]].pos, to_wrist = v3_add(to_twist, h.bind[b[3]].pos);
    const float side = right ? 1.0f : -1.0f, a = v3_len(to_elbow), c = v3_len(to_wrist);
    vec3 shoulder = v3(0.19f * side, -0.27f, 0.10f);
    vec3 way = v3_sub(hand.p, shoulder);
    const float most = (a + c) * 0.985f;
    /* The shoulder comes along when the arm is too short */
    if (v3_len(way) > most) { shoulder = v3_mad(hand.p, v3_norm(way), -most); way = v3_sub(hand.p, shoulder); }
    const float d = maxf(v3_len(way), fabsf(a - c) + 0.01f);
    const vec3 dir = v3_norm(way), out = v3_norm(beside(v3(0.55f * side, -1, 0.25f), dir));
    const float along = (a * a + d * d - c * c) / (2 * d), high = sqrtf(maxf(a * a - along * along, 0));
    const vec3 elbow = v3_mad(v3_mad(shoulder, dir, along), out, high), end = v3_mad(shoulder, dir, d);
    const vec3 rest_hinge = v3_norm(v3_cross(v3_norm(v3_add(to_elbow, to_wrist)), v3(0, 0, 1))), hinge = v3_norm(v3_cross(dir, out));
    quat q[2];
    const vec3 rest[2] = { to_elbow, to_wrist }, posed[2] = { v3_sub(elbow, shoulder), v3_sub(end, elbow) };
    for (int i = 0; i < 2; i++) {
        const vec3 x0 = v3_norm(rest[i]), z0 = v3_norm(beside(rest_hinge, x0)), x1 = v3_norm(posed[i]), z1 = v3_norm(beside(hinge, x1));
        q[i] = quat_mul(from_axes(x1, v3_cross(z1, x1), z1), inverse(from_axes(x0, v3_cross(z0, x0), z0)));
    }
    /* The forearm takes most of the hand's turn about its axis */
    const vec3 axis = v3_norm(to_wrist);
    const quat rel = quat_mul(inverse(q[1]), hand.q);
    const float s = v3_dot(v3(rel.x, rel.y, rel.z), axis);
    float angle = 2 * atan2f(s, rel.w);
    if (angle > PI_F) angle -= 2 * PI_F; else if (angle < -PI_F) angle += 2 * PI_F;
    q[1] = quat_mul(q[1], quat_axis(axis, angle * 0.35f));
    const quat half = quat_mul(q[1], quat_axis(axis, angle * 0.42f));
    local[b[0]].pos = shoulder; local[b[0]].rot = q[0];
    local[b[1]].rot = quat_mul(inverse(q[0]), q[1]);
    local[b[2]].rot = quat_mul(inverse(q[1]), half);
    local[b[3]].rot = quat_mul(inverse(half), hand.q);
}

static const bone_pose *hold_clip(const char *name, bone_pose *out) {
    pose_sample(h.skeleton, skeleton_clip(h.skeleton, name), 0, out);
    return out;
}
/* Where the hand is if its grip holds `item` */
static frame hand_on(frame item, const bone_pose *clip, int right) {
    const bone_pose *k = &clip[(right ? h.bone_r : h.bone_l)[4]];
    return mul(item, inv((frame){ k->pos, k->rot }));
}

/* --- motion --- */
static float ease_in(float t) { return t * t; }
static float ease_out(float t) { return 1 - (1 - t) * (1 - t); }
static float ease(float t) { return t * t * (3 - 2 * t); }
static place mix_place(place a, place b, float t) { return (place){ v3_lerp(a.p, b.p, t), v3_lerp(a.r, b.r, t) }; }

/* Slow draw back, fast strike that is fastest at the hit, long follow through */
static place blow(void) {
    const place none = { { 0 }, { 0 } };
    const place *back = &styles[h.thing.style].back, *hit = &styles[h.thing.style].hit, *after = &styles[h.thing.style].after;
    const float t = h.swing, c = h.contact, end = maxf(h.period * 0.95f, c + 0.3f), wind = h.thrown ? 0 : c * 0.55f, follow = c + 0.10f;
    if (t >= end) return none;
    if (t < wind) return mix_place(none, *back, ease_out(t / wind));
    if (t < c) return mix_place(*back, *hit, ease_in((t - wind) / (c - wind)));
    if (t < follow) return mix_place(*hit, *after, ease_out((t - c) / (follow - c)));
    return mix_place(*after, none, ease((t - follow) / (end - follow)));
}
static place add_place(place a, place b, float t) { return (place){ v3_mad(a.p, b.p, t), v3_mad(a.r, b.r, t) }; }

static quat quat_between(vec3 a, vec3 b) {
    a = v3_norm(a); b = v3_norm(b);
    const vec3 axis = v3_cross(a, b);
    const float w = 1 + v3_dot(a, b), n = 1 / sqrtf(maxf(v3_dot(axis, axis) + w * w, 1e-9f));
    return (quat){ axis.x * n, axis.y * n, axis.z * n, w * n };
}

/* A hand that goes for new ammunition: 0 at the port, 1 out of sight */
static float trip(float t, float from, float to) {
    const float u = clampf((t - from) / (to - from), 0, 1);
    return u < 0.4f ? ease(u / 0.4f) : u < 0.55f ? 1 : 1 - ease((u - 0.55f) / 0.45f);
}

static void bone_shift(bone_pose *local, const char *name, vec3 by, float scale) {
    const int i = skeleton_bone(g_assets.models[h.held.v.model].skeleton, name);
    if (i < 0) return;
    local[i].pos = v3_add(local[i].pos, by); local[i].scale = scale;
}

void hands_frame(const sim *s, const hands_view *v, float dt) {
    if (!prepare()) return;
    const player *p = me();
    const item_stack *stack = &p->bag[p->hotbar];
    const int item = stack_empty(stack) || v->building ? NONE16 : stack->item;
    dt = minf(dt, 0.05f);
    dress(p, s->c);

    /* Lower the old thing, raise the new one */
    if (item != h.item) { h.up -= dt / 0.12f; if (h.up <= 0) { h.up = 0; take(s, item); h.swing = h.fired = 10; h.busy = h.fetch = 0; } }
    else h.up = minf(1, h.up + dt / 0.3f);
    const float lower = item == h.item ? 1 - ease_out(h.up) : 1 - h.up;
    const thing *k = &h.thing;
    const int gun = k->style >= HOLD_PISTOL && k->style <= HOLD_HIP, bow = k->style == HOLD_BOW;

    /* Timers */
    h.swing += dt; h.fired += dt;
    h.fetch = maxf(0, h.fetch - dt / 0.55f);
    const float draw = maxf(p->draw, 0);
    h.draw += (draw - h.draw) * minf(1, dt * (draw < h.draw ? 60 : 22));
    const int aiming = bow ? draw > 0 || v->zoom > 1.05f : gun && v->zoom > 1.05f && p->reload <= 0;
    h.aim += ((aiming ? 1.0f : 0.0f) - h.aim) * minf(1, dt * 11);
    const int running = p->sprinting && v->speed > 3.5f && p->reload <= 0 && h.fired > 0.4f && h.swing > h.period && draw <= 0;
    h.run += ((running ? 1.0f : 0.0f) - h.run) * minf(1, dt * 7);
    const float steady = 1 - 0.8f * h.aim;

    /* Springs: the hands lag behind the view and swing past it */
    float dyaw = h.yaw - g.yaw; const float dpitch = h.pitch - g.pitch;
    if (dyaw > PI_F) dyaw -= 2 * PI_F; else if (dyaw < -PI_F) dyaw += 2 * PI_F;
    if (!h.settled) dyaw = 0;
    h.yaw = g.yaw; h.pitch = g.pitch;
    const float rate = 1 / maxf(dt, 0.004f);
    pull(&h.sway_x, clampf(dyaw * rate * 1.6f, -9, 9), 90, 13, dt);
    pull(&h.sway_y, clampf((h.settled ? dpitch : 0) * rate * 1.6f, -8, 8), 90, 13, dt);
    pull(&h.roll, clampf(dyaw * rate * 1.8f, -8, 8), 60, 10, dt);
    pull(&h.recoil, 0, 190, 21, dt); pull(&h.climb, 0, 150, 17, dt); pull(&h.side, 0, 150, 17, dt);
    pull(&h.jolt, 0, 260, 19, dt);
    pull(&h.drop, v->dip + clampf(-p->body.vel.y * 0.006f, -0.035f, 0.05f) * (p->body.grounded ? 0.0f : 1.0f), 120, 13, dt);

    /* The item's place, piece by piece */
    place now = add_place(styles[k->style].rest, k->rest, 1);
    now = add_place(now, styles[k->style].run, ease(h.run));
    place aimed = { { 0, k->sight > 0 ? -k->sight : -0.15f, k->style == HOLD_PISTOL ? -0.46f : -0.29f }, { 0, 0, 0 } };
    if (bow) aimed = (place){ { 0.012f, -0.075f, -0.58f }, { 0, 0, 10 } };
    now = mix_place(now, aimed, ease(clampf(h.aim, 0, 1)));
    now = add_place(now, blow(), 1);
    if (k->style == HOLD_THROW) now = add_place(now, styles[k->style].back, ease(h.draw));
    if (k->style == HOLD_POWER && h.swing < h.period + 0.1f) { now.p.x += sinf(g.time * 190) * 0.0016f; now.p.y += sinf(g.time * 233) * 0.0016f; }
    if (bow && h.draw > 0.92f) { now.p.x += sinf(g.time * 21) * 0.0007f; now.p.y += sinf(g.time * 27) * 0.0007f; }

    /* Walking swings in an eight, breathing never stops */
    const float w = v->bob * lerpf(1, 1.7f, h.run) * steady, ph = v->bob_phase;
    now.p.x += sinf(ph * 0.5f - 0.5f) * 0.0125f * w; now.p.y += (sinf(ph - 0.9f) - 0.4f) * 0.0085f * w;
    now.r.z += sinf(ph * 0.5f - 0.8f) * 1.5f * w; now.r.x += sinf(ph - 1.3f) * 0.9f * w; now.r.y += sinf(ph * 0.5f - 1) * 1.1f * w;
    const float breath = sinf(g.time * 1.55f) * steady;
    now.p.y += breath * 0.0022f; now.r.x += sinf(g.time * 1.55f - 0.7f) * 0.35f * steady;

    now.p.x += h.sway_x.x * 0.0042f * steady; now.p.y -= h.sway_y.x * 0.0036f * steady;
    now.r.y += h.sway_x.x * 0.55f * steady; now.r.x += h.sway_y.x * 0.5f * steady; now.r.z += h.roll.x * 0.55f * steady;
    now.p.z += h.recoil.x * lerpf(1, 0.75f, h.aim) + h.jolt.x * 0.5f; now.p.y += h.recoil.x * 0.12f;
    now.r.x += h.climb.x * lerpf(1, 0.45f, h.aim); now.r.y += h.side.x * 0.35f;
    now.p.y -= h.drop.x * 0.75f; now.r.x -= h.drop.x * 30;
    now.p.y -= lower * 0.34f; now.p.z += lower * 0.08f; now.r.x -= lower * 34; now.r.z += lower * 12;
    if (p->life.sleeping || v->hidden) now.p.y -= 1;

    /* Reloading: the weapon tips over, the second hand does the work */
    const float r = p->reload > 0 && h.reload > 0 ? clampf(1 - p->reload / h.reload, 0, 1) : 1;
    const float tipped = smoothf(0, 0.13f, r) * smoothf(1, 0.88f, r);
    float away = 0, bolt = 0;                                /* the hand's trip; the bolt's way */
    vec3 mag = { 0, 0, 0 };
    int at_port = 0;
    if (r < 1) {
        now = add_place(now, (place){ { -0.05f, 0.045f, 0.03f }, { 13, 14, k->reload == RELOAD_ROUNDS ? 32.0f : -24.0f } }, tipped);
        if (k->reload == RELOAD_MAGAZINE) {
            away = trip(r, 0.14f, 0.62f);
            at_port = r > 0.05f && r < 0.68f;
            now.r.x += 4 * smoothf(0.6f, 0.63f, r) * smoothf(0.72f, 0.63f, r);   /* the slap that seats it */
            bolt = smoothf(0.74f, 0.8f, r) * smoothf(0.86f, 0.84f, r);
        } else if (k->reload == RELOAD_ROUNDS) {
            const float n = 4, u = clampf((r - 0.1f) / 0.72f, 0, 0.9999f) * n;
            away = r > 0.1f && r < 0.82f ? 0.55f * trip(u - floorf(u), 0.05f, 0.95f) : 0;
            at_port = r > 0.04f && r < 0.84f;
            bolt = smoothf(0.02f, 0.08f, r) * smoothf(0.94f, 0.88f, r);
        } else { away = trip(r, 0.1f, 0.7f); at_port = r > 0.05f && r < 0.8f; bolt = smoothf(0.05f, 0.12f, r) * smoothf(0.88f, 0.8f, r); }
        mag = v3_mul(v3(-0.05f, -1, 0.25f), 0.34f * away);
    }
    /* Guns worked by hand are cycled after the shot */
    if (k->travel > 0 && r >= 1) {
        const int slow = k->kick > 1.55f;
        const float t = slow ? (h.fired - 0.22f) / 0.42f : h.fired / 0.07f;
        if (t > 0 && t < 1) { bolt = sinf(t * PI_F); if (slow) now = add_place(now, (place){ { 0, -0.01f, 0.02f }, { 3, 2, -7 } }, bolt); }
    }

    const frame it = place_frame(now);
    bone_pose pose[MAX_BONES_PER_RIG], a[MAX_BONES_PER_RIG], b[MAX_BONES_PER_RIG];
    memcpy(pose, h.bind, sizeof pose);

    /* Hands: the bow is held by the left one */
    const char *main_clip = k->right ? k->right : styles[k->style].right;
    frame left = at(-0.24f, -0.52f, -0.22f), right;
    left.q = turn(20, -20, 0);
    hold_clip(main_clip, a);
    fingers(pose, hold_clip("grip_open", b), 0, 1);
    fingers(pose, a, !bow, 1);
    if (bow) {
        left = hand_on(it, a, 0);
        /* The other one pulls the string, lets go and gets the next arrow */
        const float gone = h.fetch > 0 ? sinf(minf(1, 1 - h.fetch + 0.15f) * PI_F) : 0;
        const frame string = mul(it, at(k->left_at.x, k->left_at.y, k->left_at.z + 0.42f * h.draw));
        hold_clip(k->left, b);
        fingers(pose, b, 1, 1);
        right = hand_on(string, b, 1);
        frame quiver = at(0.34f, -0.5f, 0.0f); quiver.q = right.q;
        right = mix(right, quiver, ease(gone));
        if (h.run > 0) right = mix(right, quiver, ease(h.run));
    } else {
        right = hand_on(it, a, 1);
        if (k->left) {
            hold_clip(k->left, b);
            fingers(pose, b, 0, 1);
            frame spot = { k->left_at, turn(k->left_turn.x, k->left_turn.y, k->left_turn.z) };
            const frame hold = hand_on(mul(it, spot), b, 0);
            left = hold;
        }
        if (r < 1) {                                           /* to the port and back */
            hold_clip("grip_wide", b);
            const float to = smoothf(0.03f, 0.13f, r) * smoothf(k->reload == RELOAD_ROUNDS ? 0.95f : 0.78f, k->reload == RELOAD_ROUNDS ? 0.85f : 0.68f, r);
            frame port = { v3_add(k->port, mag), turn(-60, 0, 0) };
            const frame hold = hand_on(mul(it, port), b, 0);
            left = mix(left, hold, to);
            fingers(pose, b, 0, to);
        }
        if (k->style == HOLD_NOTHING && h.swing < h.period) fingers(pose, a, 0, 1);
    }
    /* A second hand that comes or goes does so quickly but not at once */
    if (h.settled) { const float t = minf(1, dt * 26); if (v3_dist(left.p, h.left.p) > 0.10f) left = mix(h.left, left, t); }
    h.left = left; h.right = right; h.settled = 1;
    reach(pose, 0, left);
    reach(pose, 1, right);

    /* Into the world */
    const quat view = quat_mul(quat_yaw(g.eye_yaw), quat_axis(v3(1, 0, 0), g.eye_pitch));
    /* Culling goes by the bounds of the rest pose, so that has to lie in front of the eye */
    const pak_model *am = &g_assets.models[h.arms.v.model];
    const vec3 off = v3(0, -0.2f - (am->bounds_min[1] + am->bounds_max[1]) * 0.5f, -0.5f - (am->bounds_min[2] + am->bounds_max[2]) * 0.5f);
    pose[h.bone_l[0]].pos = v3_sub(pose[h.bone_l[0]].pos, off); pose[h.bone_r[0]].pos = v3_sub(pose[h.bone_r[0]].pos, off);
    const vec3 from = v3_add(g.eye, v3_mul(quat_rotate(view, off), NEAR));
    rig_apply(&h.arms, pose, from, view, NEAR);
    rig_follow(&h.sleeve, &h.arms, from, view, NEAR);
    rig_follow(&h.glove, &h.arms, from, view, NEAR);
    h.tip_shown = 0;
    if (!h.held.v.count) return;
    const frame body = mul(it, h.inside);
    const vec3 pos = v3_add(g.eye, v3_mul(quat_rotate(view, body.p), NEAR));
    const quat q = quat_mul(view, body.q);
    const pak_model *m = &g_assets.models[h.held.v.model];
    if (m->skeleton >= 0 && k->style != HOLD_CARRY && k->style != HOLD_STICK) {
        bone_pose local[MAX_BONES_PER_RIG];
        pose_sample(m->skeleton, 0, 0, local);
        bone_shift(local, "mag", mag, at_port && away > 0.93f ? 0.001f : 1);
        bone_shift(local, "slide", v3(0, 0, k->travel * bolt), 1);
        const int crossbow = k->port.y > 0 && k->reload == RELOAD_BREECH && skeleton_bone(m->skeleton, "string_u") >= 0 && !bow;
        const u16 ammo = s->c->items[item].ammo;
        const int no_arrows = bow && (ammo == NONE16 || !slots_count(p->bag, BAG_SLOTS, ammo));
        const int empty = stack->charge == 0 || (r < 1 && r < 0.6f);
        if (bow || crossbow) {
            /* k->tip is the upper (right) end of the string at rest, k->nock its middle */
            const float loose = sinf(h.fired * 95) * 0.012f * expf(-h.fired * 9);
            const vec3 pull_to = bow ? v3(k->nock.x, k->nock.y, k->nock.z + 0.42f * h.draw + loose) : empty ? v3(0, k->nock.y, k->tip.z - 0.03f) : k->nock;
            for (int i = 0; i < 2; i++) {
                const float side = i ? -1 : 1;
                const vec3 end = bow ? v3(0, side * k->tip.y, k->tip.z) : v3(side * k->tip.x, k->tip.y, k->tip.z);
                vec3 now_end = end;
                const int limb = skeleton_bone(m->skeleton, i ? "limb_l" : "limb_u"), half = skeleton_bone(m->skeleton, i ? "string_l" : "string_u");
                if (bow && limb >= 0) {                        /* limbs bend about where they leave the riser */
                    const vec3 pivot = { 0, side * 0.2f, 0 };
                    const quat bend = quat_axis(v3(1, 0, 0), side * k->bend * h.draw);
                    local[limb].pos = v3_add(local[limb].pos, v3_sub(pivot, quat_rotate(bend, pivot)));
                    local[limb].rot = bend;
                    now_end = v3_add(pivot, quat_rotate(bend, v3_sub(end, pivot)));
                }
                if (half < 0) continue;
                const vec3 taut = v3_sub(k->nock, end), to = v3_sub(pull_to, now_end);
                const float size = v3_len(to) / v3_len(taut);
                const quat swing = quat_between(taut, to);
                local[half].pos = v3_sub(now_end, v3_mul(quat_rotate(swing, end), size));
                local[half].rot = swing; local[half].scale = size;
            }
            bone_shift(local, "arrow", v3(0, 0, bow ? 0.42f * h.draw : 0), (bow ? h.fetch > 0.25f || no_arrows : empty) ? 0.001f : 1);
        }
        const int drum = skeleton_bone(m->skeleton, "drum");
        if (drum >= 0) {                                       /* the cylinder turns by one chamber a shot */
            const vec3 axis = { 0, 0.0345f, 0 };
            const quat spin = quat_axis(v3(0, 0, 1), (h.shots + ease(clampf(h.fired / 0.12f, 0, 1)) + (r < 1 ? 6 * r : 0)) * PI_F / 3);
            local[drum].pos = v3_add(local[drum].pos, v3_sub(axis, quat_rotate(spin, axis))); local[drum].rot = spin;
        }
        rig_apply(&h.held, local, pos, q, NEAR * h.size);
    } else rig_update(&h.held, CLIP_IDLE, 0, 0, pos, q, NEAR * h.size, 1);
    const vec3 tip = v3(0, gun && k->sight > 0 ? k->sight * 0.6f : 0, m->bounds_min[2]);
    h.tip = v3_add(pos, v3_mul(quat_rotate(q, tip), NEAR * h.size));
    h.tip_shown = 1;
}
