#include "app/held.h"
#include <stdlib.h>

/* rest: where the grip is. run: added while sprinting. The blow: drawn back, at the hit and after it, relative to rest.
 * aside: added in first person between blows, it keeps the middle of the picture free. */
const style_places styles[HOLD_COUNT] = {
    [HOLD_NOTHING] = { { { 0.20f, -0.44f, -0.30f }, { 0, 6, 0 } }, { { 0 }, { 0 } }, { { 0.02f, 0.18f, 0.06f }, { 12, -10, -10 } }, { { -0.16f, 0.27f, -0.32f }, { 0, 8, 30 } }, { { -0.17f, 0.16f, -0.18f }, { -8, 16, 30 } }, "grip_fist" },
    [HOLD_CARRY] = { { { 0.20f, -0.20f, -0.46f }, { 4, 16, -4 } }, { { 0, -0.04f, 0.05f }, { -4, 14, 0 } }, { { 0.03f, 0.08f, 0.10f }, { 20, 0, 0 } }, { { -0.08f, 0.02f, -0.16f }, { -20, 0, 0 } }, { { -0.09f, -0.08f, -0.05f }, { -26, 8, 0 } }, "grip_wide", { { 0.03f, -0.015f, 0 }, { 0, 0, 0 } } },
    [HOLD_STICK] = { { { 0.23f, -0.22f, -0.46f }, { 30, 18, -10 } }, { { -0.02f, -0.05f, 0.05f }, { -6, 16, 0 } }, { { 0.04f, 0.14f, 0.10f }, { 40, -10, -8 } }, { { -0.15f, 0.03f, -0.16f }, { -45, 10, 14 } }, { { -0.22f, -0.12f, -0.06f }, { -62, 20, 20 } }, "grip_haft" },
    [HOLD_HAFT] = { { { 0.23f, -0.23f, -0.46f }, { 52, 14, -12 } }, { { -0.03f, -0.05f, 0.06f }, { 10, 14, -6 } }, { { 0.06f, 0.18f, 0.13f }, { 46, -12, -8 } }, { { -0.12f, -0.02f, -0.16f }, { -52, 10, 14 } }, { { -0.17f, -0.09f, -0.10f }, { -70, 20, 20 } }, "grip_haft", { { 0.08f, -0.03f, 0 }, { -4, -20, 0 } } },
    [HOLD_HEAVY] = { { { 0.20f, -0.25f, -0.46f }, { 46, 22, -6 } }, { { -0.04f, -0.05f, 0.06f }, { 8, 16, 0 } }, { { 0.05f, 0.20f, 0.12f }, { 40, -20, -6 } }, { { -0.11f, -0.03f, -0.16f }, { -50, -10, 8 } }, { { -0.14f, -0.09f, -0.10f }, { -66, -2, 12 } }, "grip_haft", { { 0.08f, -0.03f, 0 }, { -6, -20, -4 } } },
    [HOLD_BLADE] = { { { 0.23f, -0.24f, -0.44f }, { 46, 16, -14 } }, { { -0.03f, -0.05f, 0.06f }, { 10, 16, -6 } }, { { 0.13f, 0.15f, 0.09f }, { 22, -58, -44 } }, { { -0.16f, 0.07f, -0.17f }, { -42, 16, 62 } }, { { -0.42f, -0.08f, -0.01f }, { -58, 74, 78 } }, "grip_haft", { { 0.09f, -0.04f, 0 }, { -6, -24, -4 } } },
    [HOLD_KNIFE] = { { { 0.19f, -0.19f, -0.46f }, { 24, 22, -14 } }, { { -0.02f, -0.05f, 0.05f }, { 8, 16, 0 } }, { { 0.08f, 0.10f, 0.12f }, { 26, -40, -30 } }, { { -0.14f, 0.05f, -0.20f }, { -26, 8, 46 } }, { { -0.30f, -0.07f, -0.05f }, { -36, 56, 60 } }, "grip_haft" },
    [HOLD_SPEAR] = { { { 0.22f, -0.25f, -0.24f }, { 9, 8, 0 } }, { { -0.02f, -0.04f, 0.04f }, { 20, 22, 0 } }, { { 0.04f, 0.05f, 0.16f }, { -2, -2, 0 } }, { { -0.10f, 0.05f, -0.24f }, { -5, -5, 0 } }, { { -0.09f, 0.03f, -0.18f }, { -7, -4, 4 } }, "grip_haft", { { 0.05f, -0.02f, 0 }, { -4, -12, 0 } } },
    [HOLD_TORCH] = { { { 0.25f, -0.24f, -0.50f }, { 66, 4, -10 } }, { { -0.02f, -0.02f, 0.04f }, { -6, 10, 0 } }, { { 0.06f, 0.15f, 0.12f }, { 30, -12, -10 } }, { { -0.18f, 0.05f, -0.16f }, { -66, 8, 20 } }, { { -0.25f, -0.10f, -0.05f }, { -82, 20, 24 } }, "grip_haft", { { 0.27f, -0.15f, -0.08f }, { -18, -10, -12 } } },
    [HOLD_LAMP] = { { { 0.20f, -0.19f, -0.44f }, { 0, 3, 0 } }, { { -0.02f, -0.03f, 0.04f }, { 4, 18, 0 } }, { { 0.05f, 0.14f, 0.12f }, { 46, -10, -8 } }, { { -0.14f, 0.05f, -0.16f }, { -24, 8, 14 } }, { { -0.20f, -0.08f, -0.05f }, { -36, 18, 20 } }, "grip_thick", { { 0.04f, -0.04f, 0 }, { 0, 0, 0 } } },
    [HOLD_POWER] = { { { 0.18f, -0.24f, -0.40f }, { 2, 8, 0 } }, { { -0.02f, -0.05f, 0.05f }, { -8, 22, 0 } }, { { 0, 0.01f, 0.02f }, { 2, 0, 0 } }, { { -0.05f, 0.03f, -0.10f }, { -1, -2, 0 } }, { { -0.04f, 0.02f, -0.07f }, { -1, -1, 0 } }, "grip_pistol", { { 0.05f, -0.03f, 0 }, { 0, -6, 0 } } },
    [HOLD_PISTOL] = { { { 0.15f, -0.16f, -0.50f }, { 1, 3, -2 } }, { { 0.02f, -0.05f, 0.07f }, { 26, 18, 0 } }, { { 0.03f, 0.05f, 0.06f }, { 20, 0, 0 } }, { { -0.08f, 0.02f, -0.12f }, { -20, 0, 0 } }, { { -0.09f, -0.02f, -0.06f }, { -20, 0, 0 } }, "grip_pistol" },
    [HOLD_LONG] = { { { 0.14f, -0.175f, -0.34f }, { 1, 3, -2 } }, { { -0.03f, -0.05f, 0.05f }, { -14, 40, 12 } }, { { 0.02f, 0.02f, 0.06f }, { 5, 10, 0 } }, { { -0.04f, 0.02f, -0.16f }, { 0, -4, 0 } }, { { -0.04f, 0, -0.10f }, { 0, 0, 0 } }, "grip_pistol", { { 0.02f, -0.02f, 0 }, { -4, -4, 0 } } },
    [HOLD_HIP] = { { { 0.18f, -0.26f, -0.32f }, { 3, 5, 0 } }, { { -0.03f, -0.04f, 0.05f }, { -12, 34, 8 } }, { { 0.02f, 0.02f, 0.06f }, { 5, 10, 0 } }, { { -0.04f, 0.02f, -0.16f }, { 0, -4, 0 } }, { { -0.04f, 0, -0.10f }, { 0, 0, 0 } }, "grip_pistol", { { 0.02f, -0.02f, 0 }, { -4, -5, 0 } } },
    [HOLD_BOW] = { { { -0.10f, -0.15f, -0.52f }, { 2, -10, 34 } }, { { 0.02f, -0.07f, 0.10f }, { -26, -26, 20 } }, { { 0 }, { 0 } }, { { 0 }, { 0 } }, { { 0 }, { 0 } }, "grip_bow", { { -0.11f, -0.03f, 0 }, { 0, 0, 0 } } },
    [HOLD_THROW] = { { { 0.21f, -0.19f, -0.46f }, { 8, 12, -6 } }, { { -0.01f, -0.05f, 0.05f }, { 0, 16, 0 } }, { { 0.06f, 0.24f, 0.24f }, { 62, -8, -14 } }, { { -0.12f, 0.10f, -0.24f }, { -40, 6, 10 } }, { { -0.22f, -0.14f, -0.10f }, { -80, 14, 20 } }, "grip_wide" },
};

#define FORE "grip_fore"
#define HAFT "grip_haft"
#define PALM "grip_palm"
/* Where the second hand holds on is also in ITEMS of arms.rs, which closes it around the shape there */
static const thing things[] = {
    { "tool_hatchet_stone", HOLD_HAFT }, { "tool_hatchet_metal", HOLD_HAFT }, { "tool_hammer", HOLD_HAFT }, { "tool_hammer_stone", HOLD_HAFT },
    { "tool_wrench", HOLD_HAFT }, { "tool_sickle", HOLD_BLADE }, { "tool_knife", HOLD_KNIFE }, { "tool_knife_stone", HOLD_KNIFE }, { "wpn_dagger_bone", HOLD_KNIFE },
    { "tool_pickaxe_stone", HOLD_HEAVY, HAFT, { 0, 0, -0.2f } }, { "tool_pickaxe_metal", HOLD_HEAVY, HAFT, { 0, 0, -0.22f } },
    { "tool_shovel", HOLD_HEAVY, HAFT, { 0, 0, -0.2f } }, { "tool_shovel_wood", HOLD_HEAVY, HAFT, { 0, 0, -0.2f } },
    { "tool_torch", HOLD_TORCH }, { "tool_flashlight", HOLD_LAMP }, { "tool_scanner", HOLD_LAMP, .right = "grip_pistol" },
    { "tool_drill", HOLD_POWER }, { "tool_chainsaw", HOLD_POWER, "grip_thick", { -0.094f, 0.03f, -0.2f }, { 90, 0, 0 }, .rest = { { 0.05f, -0.04f, -0.02f }, { 10, 5, 0 } } },
    { "wpn_club", HOLD_HAFT }, { "wpn_mace", HOLD_HAFT }, { "wpn_sword", HOLD_BLADE }, { "wpn_machete", HOLD_BLADE }, { "wpn_arc_blade", HOLD_BLADE },
    { "wpn_spear_stone", HOLD_SPEAR, HAFT, { 0, 0, -0.26f }, { 0, 0, 100 } }, { "wpn_spear_metal", HOLD_SPEAR, HAFT, { 0, 0, -0.26f }, { 0, 0, 100 } },
    { "wpn_sling", HOLD_THROW, .right = HAFT }, { "wpn_grenade", HOLD_THROW, .right = HAFT }, { "wpn_molotov", HOLD_THROW }, { "wpn_mine", HOLD_THROW, .rest = { { 0, 0.02f, 0 }, { 45, 0, 0 } }, .turn = 40 },
    { "wpn_bow", HOLD_BOW, "grip_string", { 0, 0.03f, 0.176f }, .tip = { 0, 0.7f, 0.17212f }, .nock = { 0, 0, 0.17212f }, .bend = 0.3f },
    { "wpn_bow_compound", HOLD_BOW, "grip_string", { 0, 0.03f, 0.165f }, .tip = { 0, 0.5f, 0.16f }, .nock = { 0, 0, 0.16f }, .bend = 0.14f },
    { "wpn_crossbow", HOLD_LONG, FORE, { 0, 0.024f, -0.26f }, { 0, 0, 72 }, .out = 0.19f, .sight = 0.0895f, .kick = 0.6f, .reload = RELOAD_BREECH, .port = { 0, 0.09f, -0.14f }, .tip = { 0.312f, 0.026f, -0.236f }, .nock = { 0, 0.0462f, -0.06f } },
    { "wpn_pipe_pistol", HOLD_PISTOL, .sight = 0.075f, .kick = 1.5f, .reload = RELOAD_BREECH, .port = { 0, 0.05f, 0.0f } },
    { "wpn_revolver", HOLD_PISTOL, .sight = 0.0745f, .kick = 1.5f, .reload = RELOAD_ROUNDS, .port = { -0.02f, 0.04f, -0.05f } },
    { "wpn_pistol", HOLD_PISTOL, .sight = 0.0597f, .kick = 0.9f, .port = { 0, -0.08f, 0.02f }, .travel = 0.035f },
    { "wpn_laser_pistol", HOLD_PISTOL, .sight = 0.0945f, .kick = 0.25f },
    { "wpn_smg", HOLD_LONG, FORE, { 0, 0.045f, -0.2f }, { 0, 0, 72 }, .out = 0.22f, .sight = 0.0790f, .kick = 0.45f, .port = { 0, -0.03f, -0.1f }, .travel = 0.03f },
    { "wpn_rifle_auto", HOLD_LONG, "grip_haft", { 0, -0.002f, -0.33f }, { 90, 0, 0 }, .out = 0.17f, .sight = 0.1265f, .kick = 0.6f, .port = { 0, -0.03f, -0.1f }, .travel = 0.05f },
    { "wpn_rifle_bolt", HOLD_LONG, FORE, { 0, 0.07f, -0.33f }, { 0, 0, 72 }, .out = 0.1f, .above = 0.022f, .front = 0.62f, .low = 0.05f, .sight = 0.1f, .kick = 1.6f, .reload = RELOAD_ROUNDS, .port = { 0, 0.085f, -0.02f }, .travel = 0.07f },
    { "wpn_sniper", HOLD_LONG, FORE, { 0, 0.065f, -0.33f }, { 0, 0, 72 }, .out = 0.12f, .low = 0.05f, .sight = 0.1130f, .kick = 1.9f, .port = { 0, 0, -0.1f }, .travel = 0.07f },
    { "wpn_shotgun", HOLD_LONG, FORE, { 0, 0.02f, -0.36f }, { 0, 0, 72 }, .out = 0.1f, .above = 0.026f, .front = 0.65f, .low = 0.05f, .sight = 0.0735f, .kick = 2.0f, .reload = RELOAD_ROUNDS, .port = { 0, 0, -0.13f }, .travel = 0.08f },
    { "wpn_flamethrower", HOLD_HIP, "grip_haft", { 0, -0.045f, -0.327f }, { 90, 0, -50 }, .kick = 0.08f, .port = { 0, -0.05f, -0.1f } },
    { "wpn_launcher", HOLD_HIP, "grip_haft", { 0, -0.018f, -0.225f }, { 90, 0, 0 }, .out = 0.17f, .sight = 0.1465f, .kick = 2.4f, .reload = RELOAD_BREECH, .port = { 0, 0.05f, -0.3f } },
    { "wpn_coilgun", HOLD_LONG, FORE, { 0, 0.055f, -0.32f }, { 0, 0, 72 }, .out = 0.24f, .sight = 0.1385f, .kick = 0.9f },
    { "wpn_laser_rifle", HOLD_LONG, FORE, { 0, 0.055f, -0.32f }, { 0, 0, 72 }, .out = 0.17f, .sight = 0.1380f, .kick = 0.2f },
    { "wpn_plasma_rifle", HOLD_LONG, FORE, { 0, 0.03f, -0.28f }, { 0, 0, 72 }, .out = 0.24f, .sight = 0.162f, .kick = 0.7f },
    { "wpn_tesla", HOLD_HIP, FORE, { 0, 0.067f, -0.28f }, { 0, 0, 72 }, .kick = 0.12f },
    { "wpn_railgun", HOLD_LONG, FORE, { 0, 0.055f, -0.34f }, { 0, 0, 72 }, .out = 0.19f, .sight = 0.1600f, .kick = 2.2f, .port = { 0, 0, 0.1f } },
};


/* Whether the hands have a clip of this name, made for the item's real shape in arms.rs */
static int has_clip(const char *name) {
    const int arms = assets_model("arms_first_person");
    return arms >= 0 && skeleton_clip(g_assets.models[arms].skeleton, name);
}
/* The clip made for something round that comes closest, millimetres. The name ends in them */
static const char *clip_for(const char *const *names, int count, float radius, float *has) {
    int best = 0;
    float off = 1;
    for (int i = 0; i < count; i++) {
        const float r = strtof(names[i] + strlen(names[i]) - 2, 0) * 0.001f;
        if (fabsf(r - radius) < off) { off = fabsf(r - radius); best = i; *has = r; }
    }
    return has_clip(names[best]) ? names[best] : 0;
}

/* outside: as others see it, where what has no grip of its own may be larger than before one's own eyes */
static thing find(int model, int outside, xform *inside, float *size) {
    const float most = outside ? 0.22f : 0.12f;                 /* metres from the middle to the end */
    static const char *const sticks[] = { "grip_stick_06", "grip_stick_10", "grip_stick_14", "grip_stick_18", "grip_stick_22", "grip_stick_26" };
    static const char *const carried[] = { "grip_carry_10", "grip_carry_16", "grip_carry_22", "grip_carry_28", "grip_carry_34", "grip_carry_40", "grip_carry_46" };
    static const char *const flat[] = { "grip_flat_03", "grip_flat_08", "grip_flat_14", "grip_flat_20", "grip_flat_26" };
    const pak_model *m = &g_assets.models[model];
    *inside = at(0, 0, 0); *size = 1;
    const size_t kind = strcspn(m->name, "-");                  /* wpn_shotgun-pipe is held like wpn_shotgun */
    for (size_t i = 0; i < COUNT(things); i++) if (!strncmp(things[i].model, m->name, kind) && !things[i].model[kind]) {
        thing k = things[i];
        if (has_clip(k.model)) { k.right = k.model; if (k.left && k.style != HOLD_BOW) k.left = k.model; }
        return k;
    }
    float r = 0;
    /* Anything else: long things like a stick, the rest between thumb and fingers */
    thing k = { .style = HOLD_CARRY };
    const vec3 lo = { m->bounds_min[0], m->bounds_min[1], m->bounds_min[2] }, hi = { m->bounds_max[0], m->bounds_max[1], m->bounds_max[2] };
    const vec3 half = v3_mul(v3_sub(hi, lo), 0.5f), mid = v3_lerp(lo, hi, 0.5f);
    const float x = half.x, y = half.y, z = half.z, longest = maxf(x, maxf(y, z));
    const float second = maxf(minf(x, y), minf(maxf(x, y), z));
    if (longest > second * 3.2f) {
        k.style = HOLD_STICK;
        *size = minf(minf((outside ? 0.4f : 0.3f) / longest, (outside ? 0.036f : 0.026f) / maxf(second, 0.001f)), 1);
        k.right = clip_for(sticks, COUNT(sticks), second * *size, &r);
        const quat q = longest == z ? NO_TURN : longest == x ? quat_axis(v3(0, 1, 0), PI_F * 0.5f) : quat_axis(v3(1, 0, 0), -PI_F * 0.5f);
        *inside = (xform){ v3_mul(quat_rotate(q, mid), -*size), q };
        inside->p.z -= 0.1f * minf(1, longest * *size / 0.3f);
    } else if (y < minf(x, z) * 0.62f && has_clip(flat[0])) {
        /* Flat things by the narrow end, held up with the thumb on the near side. EDGE and ASIDE in arms.rs */
        *size = minf(minf(most / longest, 0.026f / maxf(y, 0.001f)), 1);
        k.right = clip_for(flat, COUNT(flat), y * *size, &r);
        const quat aside = quat_axis(v3(0, 1, 0), -55 * PI_F / 180);
        /* The rope's loose end goes to the far side */
        const quat q = quat_mul(aside, quat_axis(v3(0, 1, 0), (z > x ? PI_F * 0.5f : 0) + (strcmp(m->name, "item_rope") ? 0 : PI_F)));
        k.rest = (place){ { 0, 0.02f, 0 }, { 60, 0, 0 } }; k.turn = 40;
        inside->q = q;
        inside->p = v3_add(v3_mul(quat_rotate(q, mid), -*size), quat_rotate(aside, v3(0.028f - maxf(x, z) * *size, 0, 0)));
    } else {
        /* The narrow side goes into the hand */
        const int sideways = z < x;
        const quat q = sideways ? quat_axis(v3(0, 1, 0), PI_F * 0.5f) : NO_TURN;
        const float wide = sideways ? z : x;
        *size = minf(minf(most / longest, 0.046f / maxf(wide, 0.001f)), 1);
        *inside = (xform){ v3_mul(quat_rotate(q, mid), -*size), q };
        k.right = clip_for(carried, COUNT(carried), wide * *size, &r);
        inside->p.x += (k.right ? r : 0.036f) - wide * *size;
    }
    return k;
}
thing held_find(int model, xform *inside, float *size) { return find(model, 0, inside, size); }

/* As others see it a thing has its own size. What the hand would have to shrink a lot lies on both, a palm under each end */
thing held_outside(int model, xform *inside, float *size, float *deep) {
    thing k = find(model, 1, inside, size);
    *deep = 0;
    if (k.style != HOLD_CARRY || *size >= 0.7f || !has_clip(PALM)) return k;
    const pak_model *m = &g_assets.models[model];
    const vec3 lo = { m->bounds_min[0], m->bounds_min[1], m->bounds_min[2] }, hi = { m->bounds_max[0], m->bounds_max[1], m->bounds_max[2] };
    const vec3 half = v3_mul(v3_sub(hi, lo), 0.5f), mid = v3_lerp(lo, hi, 0.5f);
    const int across = half.z > half.x * 1.25f;                       /* the long side from hand to hand */
    const float x = across ? half.z : half.x, z = across ? half.x : half.z;
    *size = minf(1, minf(0.36f / x, minf(0.22f / half.y, 0.2f / z)));
    const float r = 0.045f, lean = 55, a = lean * PI_F / 180;   /* the palm is this far from the grip, and turned up so far */
    const float edge = maxf(minf(x * *size, 0.24f) - 0.03f, 0.05f);
    const vec3 grip = v3(edge - r * cosf(a), -half.y * *size + r * sinf(a), 0);      /* of the right hand, from the middle */
    const quat turned = quat_axis(v3(0, 0, 1), -a), back = inverse(turned), q = across ? quat_axis(v3(0, 1, 0), PI_F * 0.5f) : NO_TURN;
    *inside = (xform){ quat_rotate(back, v3_sub(v3_mul(quat_rotate(q, mid), -*size), grip)), quat_mul(back, q) };
    k.right = k.left = PALM;
    k.left_at = quat_rotate(back, v3(-2 * grip.x, 0, 0)); k.left_turn = v3(0, 0, 2 * lean);
    k.rest = (place){ { grip.x, r * sinf(a), 0 }, { 0, 0, -lean } };       /* from where the bottom lies */
    *deep = z * *size;
    return k;
}

static float ease_in(float t) { return t * t; }
static float ease_out(float t) { return 1 - (1 - t) * (1 - t); }

place held_blow(style of, float t, float c, float period, int thrown) {
    const place none = { { 0 }, { 0 } };
    const place *back = &styles[of].back, *hit = &styles[of].hit, *after = &styles[of].after;
    const float end = maxf(period * 0.95f, c + 0.3f), wind = thrown ? 0 : c * 0.55f, follow = c + 0.10f;
    if (t >= end) return none;
    if (t < wind) return mix_place(none, *back, ease_out(t / wind));
    if (t < c) return mix_place(*back, *hit, ease_in((t - wind) / (c - wind)));
    if (t < follow) return mix_place(*hit, *after, ease_out((t - c) / (follow - c)));
    return mix_place(*after, none, smoothf(follow, end, t));
}

float held_tremble(float held) { return smoothf(0.8f, 6, held); }

/* --- moving parts --- */
/* Moves a part so that its ends a, b get to c, d */
static void span(bone_pose *bone, vec3 a, vec3 b, vec3 c, vec3 d) {
    const vec3 was = v3_sub(b, a), is = v3_sub(d, c);
    bone->scale = v3_len(is) / v3_len(was);
    bone->rot = quat_between(was, is);
    bone->pos = v3_sub(c, v3_mul(quat_rotate(bone->rot, a), bone->scale));
}
static void about(bone_pose *bone, vec3 pivot, quat q) {
    bone->pos = v3_add(quat_rotate(q, v3_sub(bone->pos, pivot)), pivot);
    bone->rot = quat_mul(q, bone->rot);
}
static vec3 moved(const bone_pose *b, vec3 p) { return v3_add(b->pos, v3_mul(quat_rotate(b->rot, p), b->scale)); }

static void pose_bow(const thing *k, const held_state *st, bone_pose **b) {
    enum { STRING = 0, LIMB = 2, CAM = 4, CABLE = 6, ARROW = 8 };
    const int cams = !strcmp(k->model, "wpn_bow_compound");
    const float hum = sinf(st->fired * 95) * expf(-st->fired * 9), draw = st->draw + hum * 0.03f;
    const vec3 to = { 0, k->left_at.y * clampf(st->draw * 8, 0, 1), k->nock.z + DRAW_LENGTH * draw };
    for (int i = 0; i < 2; i++) {
        const float side = i ? -1 : 1;
        const vec3 end = { 0, side * k->tip.y, k->tip.z };
        /* The limbs bend about where they leave the riser */
        about(b[LIMB + i], v3(0, side * (cams ? 0.3f : 0.2f), 0), quat_axis(v3(1, 0, 0), side * k->bend * draw));
        vec3 from = moved(b[LIMB + i], end);
        if (cams) {                                            /* the string unwinds from the cam */
            const vec3 axle = { 0, side * 0.5f, 0.125f }, centre = moved(b[LIMB + i], axle), dir = v3_norm(v3_sub(to, centre));
            *b[CAM + i] = *b[LIMB + i];
            about(b[CAM + i], centre, quat_axis(v3(1, 0, 0), -side * draw * 3.4f));
            from = v3_mad(centre, v3(0, side * dir.z, -side * dir.y), end.z - axle.z);
        }
        span(b[STRING + i], end, k->nock, from, to);
    }
    if (cams) for (int i = 0; i < 2; i++) {
        const float side = i ? -1 : 1;
        const vec3 a = { 0.006f, -side * 0.49f, 0.095f }, c = { 0.009f, side * 0.49f, 0.15f };
        span(b[CABLE + i], a, c, moved(b[LIMB + 1 - i], a), moved(b[LIMB + i], c));
    }
    b[ARROW]->pos.z += DRAW_LENGTH * draw;
}

void held_pose(const thing *k, int model, const held_state *st, bone_pose *local) {
    static const char *const names[] = { "string_u", "string_l", "limb_u", "limb_l", "cam_u", "cam_l", "cable_a", "cable_b", "arrow", "mag", "slide", "drum", "pouch" };
    enum { ARROW = 8, MAG, SLIDE, DRUM, POUCH };
    const int skeleton = g_assets.models[model].skeleton;
    bone_pose spare = { .scale = 1 }, *b[COUNT(names)];
    pose_sample(skeleton, 0, 0, local);
    for (size_t i = 0; i < COUNT(names); i++) { const int bone = skeleton_bone(skeleton, names[i]); b[i] = bone < 0 ? &spare : &local[bone]; }
    if (k->style == HOLD_BOW) pose_bow(k, st, b);
    else if (k->tip.x > 0) {                                   /* crossbow: the string between the tips and the nut */
        const float hum = sinf(st->fired * 110) * expf(-st->fired * 10) * 0.012f;
        const vec3 slack = { 0, k->nock.y, k->tip.z - 0.03f + hum }, to = v3_lerp(slack, k->nock, st->cocked);
        for (int i = 0; i < 2; i++) { const vec3 end = { i ? -k->tip.x : k->tip.x, k->tip.y, k->tip.z }; span(b[i], end, k->nock, end, to); }
    } else if (k->style == HOLD_THROW) {                       /* sling: hangs, or whirls about the hand */
        const vec3 loop = { 0, 0.05f, 0 };
        about(b[POUCH], loop, quat_mul(quat_axis(v3(1, 0, 0), st->whirl), quat_between(v3(0, -1, 0), st->down)));
        *b[ARROW] = *b[POUCH];
    }
    if (!st->arrow) b[ARROW]->scale = 0.001f;
    b[MAG]->pos = v3_add(b[MAG]->pos, st->mag);
    if (st->no_mag) b[MAG]->scale = 0.001f;
    b[SLIDE]->pos.z += k->travel * st->bolt;
    about(b[DRUM], v3(0, 0.0345f, 0), quat_axis(v3(0, 0, 1), st->drum));
}

/* --- arms --- */
void limb_bend(vec3 upper, vec3 lower, vec3 shoulder, vec3 hand, vec3 pole, vec3 *joint, vec3 *end, quat q[2]) {
    const float a = v3_len(upper), c = v3_len(lower);
    const vec3 way = v3_sub(hand, shoulder), dir = v3_norm(way), out = v3_norm(beside(pole, dir));
    const float d = clampf(v3_len(way), fabsf(a - c) + 0.01f, (a + c) * 0.995f);
    const float along = (a * a + d * d - c * c) / (2 * d), high = sqrtf(maxf(a * a - along * along, 0));
    *joint = v3_mad(v3_mad(shoulder, dir, along), out, high); *end = v3_mad(shoulder, dir, d);
    const vec3 rest_hinge = v3_norm(v3_cross(v3_norm(v3_add(upper, lower)), v3(0, 0, 1))), hinge = v3_norm(v3_cross(dir, out));
    const vec3 rest[2] = { upper, lower }, posed[2] = { v3_sub(*joint, shoulder), v3_sub(*end, *joint) };
    for (int i = 0; i < 2; i++) {
        const vec3 x0 = v3_norm(rest[i]), z0 = v3_norm(beside(rest_hinge, x0)), x1 = v3_norm(posed[i]), z1 = v3_norm(beside(hinge, x1));
        q[i] = quat_mul(from_axes(x1, v3_cross(z1, x1), z1), inverse(from_axes(x0, v3_cross(z0, x0), z0)));
    }
}

float limb_twist(vec3 lower, quat q, quat hand) {
    const quat rel = quat_mul(inverse(q), hand);
    const float angle = 2 * atan2f(v3_dot(v3(rel.x, rel.y, rel.z), v3_norm(lower)), rel.w);
    return angle > PI_F ? angle - 2 * PI_F : angle < -PI_F ? angle + 2 * PI_F : angle;
}
