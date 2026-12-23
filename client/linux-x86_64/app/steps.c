/* Footsteps: which foot of whom comes down when, on what, and how hard. */
#include "app/app.h"
#include <stdio.h>
#include "app/steps.h"
#include "audio/audio.h"

enum { ON_SAND, ON_DIRT, ON_GRASS, ON_FOREST, ON_ROCK, ON_SNOW, ON_MUD, ON_GRAVEL, ON_WOOD, ON_METAL, ON_CONCRETE, ON_COMPOSITE, ON_WATER, ON_COUNT };
static const char *const on_names[ON_COUNT] = { "sand", "dirt", "grass", "forest", "rock", "snow", "mud", "gravel", "wood", "metal", "concrete", "composite", "water" };
static const float OWN = 0.52f;                              /* one's own feet stay in the background */
enum { TREAD_WALK, TREAD_RUN, TREAD_SOFT, TREAD_COUNT };
enum { WAY_WALK, WAY_RUN, WAY_SPRINT, WAY_BACK, WAY_RUN_BACK, WAY_LEFT, WAY_RIGHT, WAY_LOW, WAY_LOW_BACK, WAY_TURN_LEFT, WAY_TURN_RIGHT, WAY_COUNT };
static const char *const way_names[WAY_COUNT] = { "walk", "run", "sprint", "walk_back", "run_back", "walk_left", "walk_right", "crouch_walk", "crouch_back", "turn_left", "turn_right" };

typedef struct walker {
    float phase, since[2];                                  /* of the gait; cycles since each foot came down */
    float went, air, hush, turned;                          /* m/s before he stopped; seconds in the air, of silence after a landing, of turning on the spot */
    u8 known, foot, gear;                                   /* foot: the last one down, 0 left. gear: it has rustled since */
} walker;
static walker players[MAX_PLAYERS], creatures[MAX_CREATURES];
static struct { rig r; gait_ease ease; u32 look; int skeleton; } own = { .skeleton = -1 };

/* --- when --- */
/* The part of its cycle at which each foot comes down in a clip */
typedef struct contacts { float speed[WAY_COUNT], at[WAY_COUNT][2]; u8 has[WAY_COUNT]; } contacts;     /* has: 0 not looked yet, 1, 2 no such clip */
static contacts g_contacts[MAX_SKELETONS];

/* Looked up once, a clip at a time: half a millisecond each */
static int has_way(int skeleton, int w) {
    enum { SAMPLES = 64 };
    static const char *const bones[4] = { "foot_l", "toe_l", "foot_r", "toe_r" };
    contacts *c = &g_contacts[skeleton];
    if (c->has[w]) return c->has[w] == 1;
    const pak_clip *clip = skeleton_clip(skeleton, way_names[w]);
    int bone[4];
    for (int i = 0; i < 4; i++) bone[i] = skeleton_bone(skeleton, bones[i]);
    c->has[w] = clip && bone[0] >= 0 && bone[2] >= 0 ? 1 : 2;
    if (c->has[w] == 2) return 0;
    bone_pose local[MAX_BONES_PER_RIG], global[MAX_BONES_PER_RIG];
    float y[4][SAMPLES], low[4] = { 1e9f, 1e9f, 1e9f, 1e9f };
    for (int k = 0; k < SAMPLES; k++) {
        pose_sample(skeleton, clip, (float)k / SAMPLES * maxf((float)clip->frame_count / 30, 0.1f), local);
        pose_global(skeleton, local, 0, global);
        for (int i = 0; i < 4; i++) { y[i][k] = bone[i] < 0 ? 0 : global[bone[i]].pos.y; low[i] = minf(low[i], y[i][k]); }
    }
    for (int f = 0; f < 2; f++) {                            /* from where the foot is highest on to where heel or toe touch */
        float up[SAMPLES];
        int top = 0;
        for (int k = 0; k < SAMPLES; k++) {
            up[k] = minf(y[2 * f][k] - low[2 * f], bone[2 * f + 1] < 0 ? 1e9f : y[2 * f + 1][k] - low[2 * f + 1]);
            if (up[k] > up[top]) top = k;
        }
        const float down = minf(0.02f, up[top] * 0.25f);
        int k = top;
        while (up[k % SAMPLES] > down && k < top + SAMPLES) k++;
        c->at[w][f] = (float)(k % SAMPLES) / SAMPLES;
    }
    c->speed[w] = (float)clip->speed * 0.001f;
    return 1;
}

static float part(float x) { return x - floorf(x); }
static float between(float a, float b, float t) { return part(a + (part(b - a + 0.5f) - 0.5f) * t); }

static void contacts_of(const rig *r, int skeleton, float speed, int turning, float at[2]) {
    const contacts *c = &g_contacts[skeleton];
    const rig_person *p = &r->person;
    int a, b;
    if (turning) a = b = r->motion.spin > 0 ? WAY_TURN_LEFT : WAY_TURN_RIGHT;
    else if (r->motion.crouch > 0.5f) a = b = p->backing && has_way(skeleton, WAY_LOW_BACK) ? WAY_LOW_BACK : WAY_LOW;
    else if (p->side > 0.5f) a = b = p->right > 0 ? WAY_RIGHT : WAY_LEFT;
    else if (p->backing && has_way(skeleton, WAY_BACK) && has_way(skeleton, WAY_RUN_BACK)) { a = WAY_BACK; b = WAY_RUN_BACK; }
    else if (has_way(skeleton, WAY_RUN) && speed > c->speed[WAY_RUN] && has_way(skeleton, WAY_SPRINT)) { a = WAY_RUN; b = WAY_SPRINT; }
    else { a = WAY_WALK; b = WAY_RUN; }
    const int known = has_way(skeleton, a) && has_way(skeleton, b);
    const float span = c->speed[b] - c->speed[a], t = span > 0.01f ? clampf((speed - c->speed[a]) / span, 0, 1) : 0;
    for (int f = 0; f < 2; f++) at[f] = known ? between(c->at[a][f], c->at[b][f], t) : 0.5f * (float)f;
}

/* --- on what --- */
static int has(const char *id, const char *const *words) {
    for (; *words; words++) if (strstr(id, *words)) return 1;
    return 0;
}
static int made_of(const char *id) {
    static const char *const metal[] = { "container", "car", "bus_", "truck", "fuel", "tank", "pipe", "helicopter", "scrap", "metal", "vending", "server", "locker", "turbine", "tower",
                                         "barrel", "antenna", "compressor", "welder", "billboard", "loot", "safe", 0 };
    static const char *const wood[] = { "wood", "log", "stump", "tree", "desk", "table", "crate", "bark", "root", "shelf", "sofa", "palm", 0 };
    static const char *const stone[] = { "rock", "boulder", "outcrop", "ore_", "crystal", "ice", 0 }, *const loose[] = { "rubble", "stones", "pile", "mound", "cement", 0 };
    return has(id, loose) ? ON_GRAVEL : has(id, metal) ? ON_METAL : has(id, wood) ? ON_WOOD : has(id, stone) ? ON_ROCK : ON_CONCRETE;
}

/* also: something that lies on top of it, -1 = nothing */
static int underfoot(const sim *s, vec3 feet, int *also) {
    static const u8 grounds[GROUND_COUNT] = { ON_SAND, ON_DIRT, ON_GRASS, ON_FOREST, ON_ROCK, ON_SNOW, ON_MUD, ON_CONCRETE };
    static const u8 tiers[4] = { ON_WOOD, ON_METAL, ON_CONCRETE, ON_COMPOSITE };
    *also = -1;
    if (SEA_LEVEL + s->weather.flood - feet.y > 0.06f) return ON_WATER;
    ray_hit hit;                                            /* a floor may lie flush with the ground, so that is not asked */
    if (phys_raycast(s->phys, v3_add(feet, v3(0, 0.5f, 0)), v3(0, -1, 0), 0.75f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), PHYS_NONE, &hit)) switch (hit.kind) {
    case BODY_PIECE: return tiers[mini(s->c->pieces[s->pieces[hit.owner].def].tier, 3)];
    case BODY_PROP: return made_of(s->c->models[s->layout->props[hit.owner].model].id);
    case BODY_NODE: return made_of(s->c->models[s->c->nodes[s->layout->nodes[hit.owner].type].model].id);
    case BODY_LOOT: return ON_METAL;
    default: break;
    }
    const int kind = clampi((int)terrain_ground(s->ground, feet.x, feet.z), 0, GROUND_COUNT - 1);
    if (eng_env_get()->snow_cover > 0.4f && kind != GROUND_MUD) return ON_SNOW;
    if (kind == GROUND_RUBBLE) *also = ON_GRAVEL;           /* roads and yards: hard, with grit on it */
    return grounds[kind];
}

const char *steps_struck(const sim *s, vec3 at, u32 index, u16 kind) {
    int on = ON_DIRT;
    if (kind == BODY_PROP && index < (u32)s->layout->prop_count) on = made_of(s->c->models[s->layout->props[index].model].id);
    else if (kind == BODY_LOOT) { if (index < (u32)s->layout->loot_count && v3_dist(s->layout->loot[index].pos, at) < 3) on = ON_METAL; }   /* else a carcass */
    else if (kind == BODY_TERRAIN) {
        const int below = (int)terrain_ground(s->ground, at.x, at.z);
        if ((below == GROUND_ROCK || below == GROUND_RUBBLE) && eng_env_get()->snow_cover <= 0.4f) on = ON_ROCK;
    }
    return on == ON_METAL ? "hit_metal" : on == ON_WOOD ? "hit_wood" : on == ON_ROCK || on == ON_CONCRETE ? "hit_stone" : "hit_dirt";
}

/* --- how it sounds --- */
static int bank(int on, int tread) {
    static int ids[ON_COUNT][TREAD_COUNT], known;
    if (!known) for (int i = 0; i < ON_COUNT; i++) for (int k = 0; k < TREAD_COUNT; k++) {
        char name[40];
        snprintf(name, sizeof name, "footstep_%s%s", on_names[i], k == TREAD_RUN ? "_run" : k == TREAD_SOFT ? "_soft" : "");
        ids[i][k] = audio_sound(name);
        if (ids[i][k] < 0) ids[i][k] = ids[i][0] >= 0 ? ids[i][0] : audio_sound("footstep_dirt");
    }
    known = 1;
    return ids[on][tread];
}
static int extra(int gear) {
    static int ids[2] = { -2, -2 };
    if (ids[0] == -2) { ids[0] = audio_sound("step_weight"); ids[1] = audio_sound("step_gear"); }
    return ids[gear];
}

static vec3 beside(vec3 feet, float yaw, float right) { return v3_add(feet, v3(cosf(yaw) * right, 0, -sinf(yaw) * right)); }

/* One foot down. force: 1 is a common step of that kind. Up close a step has weight under it. */
static void tread(const sim *s, u32 who, int mine, vec3 feet, float yaw, int foot, int how, float force, float weight) {
    static const float reach[TREAD_COUNT] = { 35, 50, 14 };                  /* metres a walking, running and crouching step carries */
    const float dist = v3_dist(feet, g.eye), range = mine ? 70 : reach[how];   /* one's own stay near even with the camera behind */
    if (!mine && dist > range) return;
    /* Nobody's two shoes are the same, and no two people's */
    const float voice = (0.95f + 0.1f * (float)(hash_u32(who * 7919 + 13) % 256) / 255) * (foot ? 0.985f : 1.015f), loud = force * (mine ? OWN : 0.8f) * (foot ? 0.94f : 1);
    const vec3 at = beside(feet, yaw, (foot ? 1 : -1) * (mine && !scene_outside() ? 0.34f : 0.12f));
    int also;
    const int on = underfoot(s, feet, &also);
    audio_play_dry(bank(on, how), at, loud, voice, range);
    if (also >= 0) audio_play_dry(bank(also, how), at, loud * 0.55f, voice, range);
    if (weight > 0 && dist < 25) audio_play_dry(extra(0), at, loud * weight, voice, range);
}

static void walk(walker *w, const sim *s, const step_body *b, int mine, float dt) {
    const rig *r = b->r;
    const float speed = sqrtf(r->person.fwd * r->person.fwd + r->person.right * r->person.right), adv = part(r->phase - w->phase);
    w->phase = r->phase;
    w->air = b->grounded ? 0 : w->air + dt;
    w->hush = maxf(w->hush - dt, 0);
    w->turned = speed < 0.3f && fabsf(r->motion.spin) > 1.2f ? w->turned + dt : 0;
    if (!w->known || adv > 0.5f || b->still) { w->known = 1; w->since[0] = w->since[1] = 1; w->went = 0; return; }
    w->since[0] += adv; w->since[1] += adv;
    if (w->air > 0.12f || (!mine && v3_dist(b->feet, g.eye) > 72)) { w->went = 0; return; }

    const int turning = w->turned > 0.2f, how = b->crouching || turning ? TREAD_SOFT : speed > 4.9f ? TREAD_RUN : TREAD_WALK;
    if (speed > 1.2f) w->went = speed;
    else if (w->went > 0 && speed < 0.5f) {                 /* the other foot comes up to the one he stopped on */
        if (w->hush <= 0 && w->since[!w->foot] > 0.2f) { w->foot = !w->foot; w->since[w->foot] = 0; tread(s, b->who, mine, b->feet, b->yaw, w->foot, TREAD_SOFT, b->crouching ? 0.7f : 1.3f, 0); }
        w->went = 0;
    }
    if (speed < 0.3f && !turning) return;
    float at[2];
    contacts_of(r, g_assets.models[r->v.model].skeleton, speed, turning, at);
    for (int f = 0; f < 2; f++) {
        if (w->since[f] < 0.6f || part(r->phase - at[f]) > 0.25f) continue;
        w->since[f] = 0; w->foot = (u8)f; w->gear = 0;
        if (w->hush > 0) continue;
        /* Within a kind of tread the pace still tells */
        const float force = turning ? 0.75f : how == TREAD_RUN ? lerpf(0.8f, 1, clampf((speed - 4.9f) / 1.6f, 0, 1)) : how == TREAD_SOFT ? lerpf(0.7f, 1, clampf(speed / 2, 0, 1)) : lerpf(0.6f, 1, clampf((speed - 0.5f) / 3, 0, 1));
        tread(s, b->who, mine, b->feet, b->yaw, f, how, force, how == TREAD_RUN ? 0.55f : how == TREAD_WALK ? 0.3f : 0);
    }
    /* Clothes and straps move when the leg swings through, between two steps */
    if (!w->gear && w->since[w->foot] > 0.2f && !turning) {
        w->gear = 1;
        if (mine || v3_dist(b->feet, g.eye) < 14) audio_play_dry(extra(1), v3_add(b->feet, v3(0, 1.1f, 0)), (how == TREAD_RUN ? 1.3f : how == TREAD_SOFT ? 0.45f : 0.75f) * (mine ? 0.7f : 0.8f), 1, mine ? 70 : 25);
    }
}

void steps_reset(void) {
    memset(players, 0, sizeof players);
    memset(creatures, 0, sizeof creatures);
}

void steps_own(const sim *s, const rig *shown, vec3 feet, float yaw, int walks, float dt) {
    const player *p = &s->players[g.me];
    rig *r = &own.r;
    if (own.skeleton < 0 || own.look != p->look) {
        const int model = assets_model(look_of(p->look).woman ? "char_woman_0_0" : "char_man_0_0");
        own.look = p->look;
        if (model < 0) return;
        own.skeleton = g_assets.models[model].skeleton;
        r->v.model = (u16)model;
    }
    if (shown) { r->phase = shown->phase; r->person = shown->person; r->motion = shown->motion; }
    else {
        rig_motion *m = &r->motion;
        m->walk = 1.6f; m->run = 4;
        gait_follow(m, &own.ease, p->life.dead ? v3(0, 0, 0) : p->body.vel, yaw, p->life.health, dt);
        m->crouch = lerpf(m->crouch, p->crouching, 1 - expf(-dt * 8));
        person_step(r, own.skeleton, -1, -1, dt, 0);
    }
    const step_body b = { .r = r, .feet = feet, .yaw = yaw, .who = p->look, .grounded = walks || p->body.grounded, .crouching = p->crouching,
                          .still = p->life.dead || (!walks && (p->life.sleeping || player_rests(p))) };
    walk(&players[g.me], s, &b, 1, dt);
}

/* The weight settles a moment after the foot is down */
float steps_own_bob(void) { return own.skeleton < 0 || !has_way(own.skeleton, WAY_WALK) ? 0 : 4 * PI_F * part(own.r.phase - g_contacts[own.skeleton].at[WAY_WALK][0] - 0.05f) + 1.5f * PI_F; }

void steps_player(const sim *s, u32 who, const step_body *b, float dt) { if (who < MAX_PLAYERS && rig_is_person(b->r)) walk(&players[who], s, b, 0, dt); }
void steps_creature(const sim *s, u32 index, const step_body *b, float dt) { if (index < MAX_CREATURES && rig_is_person(b->r)) walk(&creatures[index], s, b, 0, dt); }

static float facing(const sim *s, u32 who) { return who == g.me ? g.yaw : s->players[who].yaw; }

void steps_unseen(const sim *s, u32 who, vec3 feet, float carries) {
    walker *w = &players[who];
    w->foot = !w->foot;
    tread(s, s->players[who].look, 0, feet, facing(s, who), w->foot, carries > 10 ? TREAD_RUN : carries > 4 ? TREAD_WALK : TREAD_SOFT, 1, 0);
}

void steps_jump(const sim *s, u32 who, vec3 feet) {
    const int mine = who == g.me;
    walker *w = &players[who];
    w->foot = !w->foot;
    tread(s, s->players[who].look, mine, feet, facing(s, who), w->foot, TREAD_WALK, 0.9f, 0.5f);
    audio_play_dry(audio_sound("jump"), v3_add(feet, v3(0, 1.1f, 0)), mine ? 0.7f : 0.9f, 1, mine ? 70 : 20);
}

void steps_land(const sim *s, u32 who, vec3 feet, float fall) {
    const int mine = who == g.me;
    const float hard = clampf((fall - 3) / 7, 0, 1), force = lerpf(0.75f, 1.35f, hard);
    walker *w = &players[who];
    /* Both feet, one a little lighter, and the body behind them */
    tread(s, s->players[who].look, mine, feet, facing(s, who), 0, TREAD_RUN, force, 1.3f);
    tread(s, s->players[who].look, mine, feet, facing(s, who), 1, TREAD_WALK, force, 0);
    audio_play_dry(audio_sound("land"), v3_add(feet, v3(0, 0.5f, 0)), lerpf(0.25f, 1, hard) * (mine ? 0.7f : 0.9f), 1, mine ? 70 : 40);
    w->hush = 0.16f;
    w->since[0] = w->since[1] = 0.3f;
    w->went = 0;
}
