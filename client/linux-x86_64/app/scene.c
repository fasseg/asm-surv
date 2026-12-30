/* What the simulation looks and sounds like: camera, instances, weather, lights, particles, sounds. */
#include <stdio.h>
#include "app/human.h"
#include "app/hands.h"
#include "app/xform.h"
#include "app/online.h"
#include "app/steps.h"
#include "app/links.h"
#include "world/caves.h"
#include <stdlib.h>

#define DISTANT 90.0f

#define AFTERGLOW 75.0f            /* seconds embers glow and smoke after the fire */

typedef struct piece_vis { vis v; u16 def; u8 open; vec3 pos; float yaw, shown_yaw; float hp, embers; } piece_vis;
typedef struct creature_vis { rig body; vis weapon; u16 def; u8 on; vec3 prev; float prev_yaw;
    gait_ease ease; float side, up, drift, lunge, tip, jaws; vec3 slope;   /* eased, for the animation */
    vec3 shown; quat faces; float scale; vec3 muzzle; } creature_vis;    /* where it was drawn last; the end of what it holds */
typedef struct faller { vis v; vec3 pos; float yaw, scale, t, dir; int leafy; } faller;

static piece_vis pieces[MAX_PIECES];
static vis containers[MAX_CONTAINERS];
static u8 container_looted[MAX_CONTAINERS];
static u32 container_owner[MAX_CONTAINERS];
static creature_vis creatures[MAX_CREATURES];
static vis drops[MAX_DROPS], shots[MAX_PROJECTILES];
/* Shots of those seen from outside wait for the pose of their frame: with the first one the gun has only just come up */
static struct { sim_event e; int jump; } late[64];
static int late_count;
static u16 drop_item[MAX_DROPS]; static u8 shot_kind[MAX_PROJECTILES];
static vec3 shot_prev[MAX_PROJECTILES];
/* What flew in the last frame. kind + 1, 0 = nothing. shown: where it was drawn; aside: from there to where it is, because
   shots leave the eye and are seen to leave the barrel, which is ahead of the eye by that much */
static struct { u8 kind, from; u16 item; vec3 pos, vel, shown, aside; float ahead; } flying[MAX_PROJECTILES];
/* Balls of plasma fired a moment ago. Online one is told with the snapshots, when it may have landed long since: until the true
   one turns up its double flies from `from` along `way`. eye, dir: its true way, by which its end is known */
static struct bolt { vec3 from, way, eye, dir; float speed, reach, flown; u64 tick; u8 used, twin, machine; } bolts[48]; static int bolt_next;
static faller fallers[16];
/* Arrows and spears that came down. The game leaves most of them there to be picked up and breaks the rest: one that stays
   stands in the ground where it went in, one that broke in wood or flesh is seen there for a while */
typedef enum came_down { INTO_GROUND, INTO_WOOD, INTO_FLESH, OFF_HARD } came_down;
static struct landing { vis v; u8 used, into, settled; u16 item; u32 creature; int bone; vec3 hit; xform at; float age; } landings[32]; static int landing_next;
static struct { u8 stands; u16 count; float seen; vec3 hit; xform at; } lying[MAX_DROPS];

static vec3 player_prev; static float eye_prev, eye_now;
static human self;
static human others[MAX_PLAYERS]; static vec3 other_prev[MAX_PLAYERS]; static float other_shot[MAX_PLAYERS];      /* everybody else in a shared world */
static u8 swung[MAX_PLAYERS];                                /* a blow has begun, its number in its row + 1: one that follows another at once would not show otherwise */
static vis ghost; static int ghost_model = -1;
static float bob_phase, bob_amount, swing_t = 1, swing_time = 1, kick, land_dip, zoom = 1, shake;
static u8 shown_gone[MAX_NODES];
static u8 down_wait[MAX_NODES];    /* felled by an event, counts the looks until its state agrees */
static sim *attached;

/* --- sound --- */
enum { AMB_WIND, AMB_STORM, AMB_RAIN, AMB_RAIN_ROOF, AMB_DUST, AMB_BLIZZARD, AMB_SEA, AMB_DAY, AMB_NIGHT, AMB_MARSH, AMB_CAVE, AMB_COUNT };
static const char *const amb_names[AMB_COUNT] = { "wind", "storm", "rain", "rain_roof", "dust", "blizzard", "sea", "day", "night", "marsh", "cave" };
enum { MOOD_MENU, MOOD_DAY, MOOD_NIGHT, MOOD_DANGER };
static const char *const music_names[] = { "music_menu", "music_day", "music_night", "music_danger" };
static const char *const loop_names[] = { "campfire", "forge", "machine", "generator", "wind_turbine", "pump", "electric_hum", "alarm", "drone_hum" };
enum { LOOP_FIRE, LOOP_FORGE, LOOP_MACHINE, LOOP_GENERATOR, LOOP_TURBINE, LOOP_PUMP, LOOP_HUM, LOOP_ALARM, LOOP_DRONE, LOOP_COUNT };
static u32 amb_voice[AMB_COUNT], music_voice, loop_voice[LOOP_COUNT];
static float amb_level[AMB_COUNT], loop_level[LOOP_COUNT], music_pause = 1.5f;
static int music_mood;
static vec3 loop_pos[LOOP_COUNT]; static float loop_near[LOOP_COUNT];
static float danger;

static void sound_at(const char *name, vec3 pos, float volume, float range) {
    audio_play_at(audio_sound(name), BUS_SFX, pos, volume, 1, range);
}
static void sound(const char *name, audio_bus bus, float volume) { audio_play(audio_sound(name), bus, volume, 1); }

/* Strokes, while there is no ground underfoot */
static void swim_frame(float dt) {
    static float next;
    const capsule_state *const b = &me()->body;
    const float speed = sqrtf(b->vel.x * b->vel.x + b->vel.z * b->vel.z);
    if (!me()->in_water || b->grounded || me()->life.dead || speed < 0.5f) { next = 0.25f; return; }
    next -= dt * clampf(speed / 2, 0.6f, 1.5f);
    if (next > 0) return;
    next = 1.05f;
    sound("swim", BUS_SFX, 0.7f);
}

static void loop_want(int kind, vec3 pos) {
    const float d = v3_dist(pos, g.eye);
    if (d < loop_near[kind]) { loop_near[kind] = d; loop_pos[kind] = pos; }
}

/* One piece at a time with minutes of silence between them. Danger cuts in, day and night wait for the end. */
static void music_frame(int mood, float dt) {
    static rng dice = { 77 };
    if (mood != music_mood && (mood == MOOD_DANGER || music_mood == MOOD_DANGER || mood == MOOD_MENU || music_mood == MOOD_MENU)) {
        audio_stop(music_voice, mood == MOOD_DANGER ? 3 : 7);
        music_voice = 0;
        music_pause = mood == MOOD_DANGER ? 0.5f : mood == MOOD_MENU ? 2 : rng_range(&dice, 40, 90);
    }
    music_mood = mood;
    if (music_voice) {
        if (audio_playing(music_voice)) return;
        music_voice = 0;
        music_pause = mood == MOOD_DANGER ? 4 : mood == MOOD_MENU ? 15 : rng_range(&dice, 150, 360);
    }
    if ((music_pause -= dt) > 0) return;
    music_voice = audio_play(audio_sound(music_names[mood]), BUS_MUSIC, 1, 1);
    music_pause = 5;                                           /* when it could not start */
}

/* What the body says when it is in trouble */
static void body_sounds(const player *p, float dt) {
    static float beat, breath, cough, tick, dose, drawn;
    static rng dice = { 31 };
    const survival *l = &p->life;
    beat -= dt; breath -= dt; cough -= dt; tick -= dt;
    if (l->dead) return;
    if (l->health < 25 && beat <= 0) { sound("heartbeat", BUS_SFX, 1 - l->health / 50); beat = 0.75f + l->health * 0.012f; }
    if (l->body_temp < 35 && breath <= 0) { sound("breath_cold", BUS_SFX, 1); breath = rng_range(&dice, 4, 8); }
    if (l->toxicity > 40 && cough <= 0) { sound("cough", BUS_SFX, 0.7f); cough = rng_range(&dice, 9, 22); }
    if (l->radiation > dose && tick <= 0) { sound("geiger", BUS_SFX, 0.8f); tick = rng_range(&dice, 0.15f, 0.7f); }
    dose = l->radiation;
    if (p->draw > 0 && drawn <= 0) sound("bow_draw", BUS_SFX, 1);
    drawn = p->draw;
}

static void sounds_frame(const sim *s, float dt) {
    int mood = MOOD_MENU;
    float want[AMB_COUNT] = { 0 };
    if (s) {
        const weather *w = &s->weather;
        const vec3 p = me()->body.pos;
        const float roof = me()->life.sheltered || is_sheltered(s, p) ? 1 : 0, sun = sun_height(s->time), open = 1 - 0.6f * roof;
        const biome b = terrain_biome(s->ground, p.x, p.z);
        want[AMB_WIND] = clampf(w->wind / 14, 0.12f, 0.9f) * open;
        want[AMB_STORM] = smoothf(12, 24, w->wind) * open;
        want[AMB_RAIN] = maxf(w->rain, w->acid) * (roof > 0 ? 0.25f : 0.9f);
        want[AMB_RAIN_ROOF] = maxf(w->rain, w->acid) * roof;
        want[AMB_DUST] = w->dust * open;
        want[AMB_BLIZZARD] = w->snow * open;
        want[AMB_SEA] = s->ground->map == MAP_DRY ? 0 : smoothf(18, 0, p.y) * (b == BIOME_COAST ? 0.8f : 0.3f) * open;   /* a lake has no surf */
        want[AMB_DAY] = b == BIOME_FOREST || b == BIOME_DESERT || b == BIOME_COAST || b == BIOME_SAVANNA ? smoothf(0, 0.2f, sun) * (1 - w->cloud * 0.6f) * open : 0;
        want[AMB_NIGHT] = smoothf(0, -0.2f, sun) * (1 - maxf(w->rain, w->snow)) * open;
        want[AMB_MARSH] = b == BIOME_MARSH ? 0.8f * open : 0;
        want[AMB_CAVE] = 0.25f * roof;
        danger = maxf(danger - dt / 14, raid_near(s, me()->body.pos) ? 1 : 0);
        mood = danger > 0.45f ? MOOD_DANGER : sun > 0 ? MOOD_DAY : MOOD_NIGHT;
        audio_muffle(roof);
        body_sounds(me(), dt);
    } else { want[AMB_SEA] = 0.6f; want[AMB_WIND] = 0.3f; audio_muffle(0); }
    music_frame(mood, dt);
    for (int i = 0; i < AMB_COUNT; i++) {
        amb_level[i] += (want[i] - amb_level[i]) * minf(dt * 0.9f, 1);
        if (!amb_voice[i] && amb_level[i] > 0.01f) amb_voice[i] = audio_loop(audio_sound(amb_names[i]), BUS_AMBIENT, amb_level[i], 1);
        audio_voice_set(amb_voice[i], v3(0, 0, 0), amb_level[i], 1);
    }
    for (int i = 0; i < LOOP_COUNT; i++) {
        const float target = loop_near[i] < 45 ? 1 : 0;
        loop_level[i] += clampf(target - loop_level[i], -dt * 1.5f, dt * 1.5f);
        if (!loop_voice[i] && target > 0) loop_voice[i] = audio_play_at(audio_sound(loop_names[i]), BUS_SFX, loop_pos[i], loop_level[i], 1, 45);
        audio_voice_set(loop_voice[i], loop_pos[i], loop_level[i], 1);
        if (loop_voice[i] && loop_level[i] <= 0) { audio_stop(loop_voice[i], 0.1f); loop_voice[i] = 0; }
        loop_near[i] = 1e9f;
    }
}

/* --- setup --- */
void scene_init(void) {
    vis_init();
    vis_reset();
    for (int i = 0; i < LOOP_COUNT; i++) loop_near[i] = 1e9f;
    float *roof = eng_roof_get();
    for (int i = 0; i < 1024; i++) roof[i] = -1e9f;
    memset(eng_cover_get(), 0, 8192);
}

void scene_attach(sim *s) {
    for (int i = 0; i < MAX_CREATURES; i++) { rig_free(&creatures[i].body); }
    human_free(&self); hands_hide();
    scene_crowd(0, 0);
    for (int i = 0; i < MAX_PLAYERS; i++) human_free(&others[i]);
    steps_reset();
    vis_reset(); links_reset();
    late_count = 0;
    memset(pieces, 0, sizeof pieces); memset(containers, 0, sizeof containers); memset(creatures, 0, sizeof creatures);
    memset(drops, 0, sizeof drops); memset(shots, 0, sizeof shots); memset(fallers, 0, sizeof fallers); memset(shown_gone, 0, sizeof shown_gone); memset(down_wait, 0, sizeof down_wait); memset(flying, 0, sizeof flying); memset(bolts, 0, sizeof bolts); memset(landings, 0, sizeof landings); memset(lying, 0, sizeof lying);
    ghost = (vis){ 0 };
    ghost_model = -1;
    for (int i = 0; i < MAX_CREATURES; i++) creatures[i].body.slot = -1;
    hands_reset();
    fx_reset();
    danger = 0;
    attached = s;
    stream_reset(s);
    if (!s) {                                                  /* the title's drowned skyline */
        eng_terrain_set(0, 0, 0, 0, 0);
        static const struct { const char *model; float x, y, z, yaw; } skyline[] = {
            { "apartment_block", -62, -6, 14, 0.3f }, { "apartment_block", -95, -8, -22, 1.2f }, { "apartment_block", -120, -10, 34, 2.0f }, { "apartment_block", -150, -7, -58, 0.1f },
            { "apartment_block", -170, -11, 8, 0.8f }, { "apartment_block", -210, -8, 70, 1.6f }, { "apartment_block", -225, -12, -30, 0.5f }, { "radio_tower", -135, -9, -9, 0 } };
        for (size_t i = 0; i < COUNT(skyline); i++) {
            const int m = content_find_model(&g.c, skyline[i].model);
            if (m >= 0) (void)vis_create_content(m, v3(skyline[i].x, skyline[i].y, skyline[i].z), skyline[i].yaw, 1, TINT_DEFAULT);
        }
        return;
    }
    eng_terrain_set(s->ground->height, s->ground->splat, TERRAIN_N, TERRAIN_STEP, g_assets.ground);
    player_prev = me()->body.pos;
    eye_prev = eye_now = player_eye(s, g.me).y - player_prev.y;
    for (int i = 0; i < s->layout->node_count; i++) shown_gone[i] = s->nodes[i].gone;
    const vec3 eye = player_eye(s, g.me);
    stream_update(s, eye, set.view_distance, 1);
    eng_gfx_reset_history();
}

/* --- events --- */
static const char *creature_sound(const creature_def *d, const char *what) {
    static char name[48];
    const char *kind = d->mind == MIND_DRONE ? "drone" : d->mind == MIND_HUMAN ? "human" : strstr(d->id, "wolf") ? "wolf" : strstr(d->id, "boar") ? "boar"
        : strstr(d->id, "deer") ? "deer" : strstr(d->id, "bear") ? "bear" : strstr(d->id, "crawl") ? "crawler" : "mutant";
    const char *call = !strcmp(kind, "wolf") ? "howl" : !strcmp(kind, "boar") ? "grunt" : !strcmp(kind, "deer") ? "call" : !strcmp(kind, "bear") ? "roar"
        : !strcmp(kind, "crawler") ? "hiss" : !strcmp(kind, "human") ? "shout" : !strcmp(kind, "drone") ? "alert" : "moan";
    snprintf(name, sizeof name, "%s_%s", kind, !strcmp(what, "call") ? call : !strcmp(what, "attack") && d->mind == MIND_DRONE ? "shoot" : what);
    return name;
}
static const char *shot_sound(const content *c, u16 item) {
    if (item >= c->item_count) return "turret";
    const item_def *d = &c->items[item];
    const char *id = d->id;
    if (d->attack == ATTACK_BOW) return "bow_release";
    if (d->attack == ATTACK_THROW) return "swing";
    if (strstr(id, "coil") || strstr(id, "rail")) return "coilgun";
    if (strstr(id, "plasma")) return "plasma";
    if (strstr(id, "tesla")) return "tesla";
    if (strstr(id, "laser")) return "laser";
    if (strstr(id, "shotgun")) return "shot_shotgun";
    if (strstr(id, "sniper") || strstr(id, "launcher")) return "shot_sniper";
    if (strstr(id, "rifle")) return "shot_rifle";
    return "shot_pistol";
}
/* The wooden sound has the bare name */
static const char *piece_sound(const content *c, u16 def, const char *wooden) {
    static char name[48];
    const int tier = def < c->piece_count ? c->pieces[def].tier : 0;
    snprintf(name, sizeof name, "%s%s", wooden, tier == 0 ? "" : tier == 2 ? "_stone" : "_metal");
    return name;
}
/* Where a tree that falls by itself or by somebody unseen is hit from: from here */
static vec3 feet_of(const sim *s, u32 who) { return who < MAX_PLAYERS && player_active(s, who) ? s->players[who].body.pos : me()->body.pos; }

/* What it is made of, for what flies off it */
static fx_stuff stuff_of_node(const node_def *d, u32 *color) {
    static const struct { const char *id; u32 color; } looks[] = {
        { "burnt", 0xff34383c }, { "dead", 0xff7c9cb0 }, { "log_", 0xff7c9cb0 }, { "palm", 0xff749cb8 }, { "mangrove", 0xff5478a4 }, { "tree_", 0xff74a8cc },
        { "copper", 0xff6c8c70 }, { "coal", 0xff303234 }, { "iron", 0xff4c6484 }, { "quartz", 0xffe4e4e8 }, { "lithium", 0xffc8b8d0 }, { "titanium", 0xff605c5c },
        { "uranium", 0xff58a088 }, { "ice", 0xfff0e4d4 }, { "clay", 0xff486c98 }, { "salt", 0xffd8e0e4 }, { "scrap", 0xff40546c }, { "car", 0xff40546c }, { "barrel", 0xff38485c },
        { "cactus", 0xff4c8c60 }, { "flax", 0xff5c9c78 }, { "reeds", 0xff60a0a0 } };
    *color = 0;
    for (size_t i = 0; i < COUNT(looks); i++) if (strstr(d->id, looks[i].id)) { *color = looks[i].color; break; }
    return d->tool == TOOL_CHOP ? STUFF_WOOD : d->tool == TOOL_MINE ? STUFF_STONE : d->tool == TOOL_HAMMER || d->tool == TOOL_WIRE ? STUFF_METAL : d->tool == TOOL_DIG ? STUFF_DIRT : STUFF_PLANT;
}
static int leafy(const node_def *d) { return d->tool == TOOL_CHOP && !strstr(d->id, "dead") && !strstr(d->id, "burnt") && !strstr(d->id, "log_"); }
static u32 ground_color(const sim *s, vec3 at) {
    static const u32 colors[GROUND_COUNT] = { 0xff84a4b8, 0xff7494ac, 0xff587488, 0xff48607c, 0xff8c9294, 0xffecece8, 0xff344458, 0xff888c90 };
    const int kind = clampi((int)terrain_ground(s->ground, at.x, at.z), 0, GROUND_COUNT - 1);
    return eng_env_get()->snow_cover > 0.4f && kind != GROUND_MUD ? colors[GROUND_SNOW] : colors[kind];
}

static void node_felled(const sim *s, u32 node, u32 who) {
    const node_spawn *n = &s->layout->nodes[node];
    const node_def *d = &s->c->nodes[n->type];
    const float height = s->c->models[d->model].height * n->scale;
    if (height < (d->stump_model < s->c->model_count ? 0.8f : 3) || d->tool != TOOL_CHOP) {       /* what leaves a stump falls, however small */
        u32 color;
        const fx_stuff stuff = stuff_of_node(d, &color);
        if (d->pickup || stuff == STUFF_PLANT) fx_burst(BURST_DUST, v3_add(n->pos, v3(0, 0.3f, 0)), v3(0, 1, 0), 0.25f, 0x60707880);   /* a handful leaves no cloud to stand in */
        else for (int i = 0; i < 3; i++) fx_impact(stuff, v3_add(n->pos, v3(0, height * (0.2f + 0.25f * (float)i), 0)), v3(0, 1, 0), 1.6f, color);      /* it breaks apart */
        sound_at(d->tool == TOOL_MINE ? "rock_break" : "pickup", n->pos, 1, 40);
        return;
    }
    sound_at("tree_fall", n->pos, 1, 90);
    for (size_t i = 0; i < COUNT(fallers); i++) if (!fallers[i].v.count) {
        const vec3 away = v3_sub(n->pos, feet_of(s, who));     /* away from whoever felled it, the same on every screen */
        fallers[i] = (faller){ vis_create_content(d->model, n->pos, n->yaw, n->scale, stream_node_tint(node)), n->pos, n->yaw, n->scale, 0, atan2f(away.x, away.z), leafy(d) };
        break;
    }
    if (leafy(d)) fx_burst(BURST_LEAVES, v3_add(n->pos, v3(0, height * 0.5f, 0)), v3(0, 1, 0), 1.5f, 0xff34506a);
}

/* --- shots and hits --- */
static vec3 eye_of(const sim *s, u32 who) { return who < MAX_PLAYERS && player_active(s, who) ? player_eye(s, who) : g.eye; }
static vec3 look_of_player(const sim *s, u32 who) {
    if (who == g.me || who >= MAX_PLAYERS || !player_active(s, who)) return look_dir(g.yaw, g.pitch);
    return look_dir(s->players[who].yaw, s->players[who].pitch);
}
/* The muzzle of somebody seen from outside, asked for when he stands as this frame shows him. One whose gun is down or who is not shown: about where it would be */
static vec3 held_out(const human *h, vec3 eye, vec3 dir) {
    if (h && h->shown && h->tip_shown) {
        const vec3 to = v3_sub(h->tip, eye);
        const float ahead = v3_dot(to, dir);
        /* The gun jumps back and up while the flash is seen: where it is halfway through that */
        const float jumps = minf(h->thing.kick, 1);
        if (h->snap || (ahead > 0.15f && v3_len(v3_mad(to, dir, -ahead)) < 0.8f)) return v3_add(v3_mad(h->tip, dir, -0.01f - 0.045f * jumps), v3(0, 0.035f * jumps, 0));
    }
    return v3_mad(v3_mad(v3_add(eye, v3(0, -0.4f, 0)), v3_norm(v3(-dir.z, 0, dir.x)), 0.1f), dir, 0.8f);
}
/* Out of the barrel as it is seen, not out of the eye. size: how large its fire is to be drawn */
static vec3 muzzle_of(u32 who, vec3 eye, vec3 dir, float *size) {
    vec3 tip;
    *size = 1;
    if (who == g.me || who == NOBODY) {
        if (scene_outside()) return held_out(&self, eye, dir);
        *size = 0.5f;                                           /* the hands are drawn at half their size, see hands.c */
        return hands_tip(&tip) ? v3_mad(tip, dir, 0.02f) : v3_mad(eye, dir, 0.9f);
    }
    return held_out(who < MAX_PLAYERS ? &others[who] : 0, eye, dir);
}
static fx_gun gun_of(const content *c, u16 item) {
    static const struct { const char *id; fx_gun gun; } kinds[] = { { "shotgun", GUN_SHOTGUN }, { "scatter", GUN_SHOTGUN }, { "coil", GUN_COIL }, { "rail", GUN_RAIL }, { "laser", GUN_LASER },
        { "tesla", GUN_TESLA }, { "plasma", GUN_PLASMA }, { "flame", GUN_FLAME }, { "launcher", GUN_ROCKET }, { "rifle", GUN_RIFLE }, { "sniper", GUN_RIFLE } };
    for (size_t i = 0; item < c->item_count && i < COUNT(kinds); i++) if (strstr(c->items[item].id, kinds[i].id)) return kinds[i].gun;
    return GUN_PISTOL;
}
static float water_level(const sim *s) { return SEA_LEVEL + s->weather.flood; }
/* Shots go on below the water, but what one sees of them ends with a splash where they went in */
static vec3 to_water(const sim *s, vec3 from, vec3 to, float splash) {
    const float level = water_level(s);
    if (from.y <= level || to.y >= level) return to;
    const vec3 in = v3_lerp(from, to, (from.y - level) / (from.y - to.y));
    if (splash > 0 && v3_dist(in, g.eye) < 140) fx_burst(BURST_SPLASH, in, v3(0, 1, 0), splash, 0);
    return in;
}
/* How far a shot gets before the world or a creature stops it */
static float shot_reach(const sim *s, vec3 from, vec3 dir, float most) {
    ray_hit hit;
    if (phys_raycast(s->phys, from, dir, most, BODY_SOLID, PHYS_NONE, &hit)) most = hit.t;
    for (int i = 0; i < s->creature_top; i++) {
        const creature *k = &s->creatures[i];
        if (!k->used || k->mode == CM_DEAD) continue;
        const creature_def *d = &s->c->creatures[k->def];
        const vec3 to = v3_sub(v3_add(k->body.pos, v3(0, d->height * 0.5f, 0)), from);
        const float t = v3_dot(to, dir), r = maxf(d->radius, d->height * 0.5f);
        if (t > r && t < most && v3_dot(to, to) - t * t < r * r) most = t;
    }
    return most;
}
/* Tracers for one pull of the trigger. Each goes where its bullet does, as far as this screen knows: what was hit at once is
   among the events, the rest is still flying. Online the shot is told and the bullet mostly is not: then it is the aim that counts */
static void tracers(const sim *s, fx_gun gun, vec3 from, vec3 eye, vec3 dir, int by, u32 owner, float most) {
    enum { MOST = 5 };
    const float loose = gun == GUN_SHOTGUN ? 0.985f : 0.996f;
    int n = 0;
    for (int i = 0; i < s->event_count && n < MOST; i++) {
        const sim_event *h = &s->events[i];
        if (h->kind != EV_HIT_GROUND && h->kind != EV_HIT_PIECE && h->kind != EV_HIT_NODE) continue;
        const vec3 to = v3_sub(h->pos, eye);
        if (v3_len(to) > most || v3_dot(v3_norm(to), dir) < loose) continue;
        fx_shot(gun, from, to_water(s, eye, h->pos, 0.6f));
        n++;
    }
    for (int i = 0; i < s->projectile_top && n < MOST; i++) {
        const projectile *p = &s->projectiles[i];
        if (!p->used || p->kind != PROJ_BULLET || p->from_player != by || (by == 1 && p->owner != owner)) continue;
        const vec3 way = v3_norm(p->vel);
        if (v3_dist(p->pos, eye) > v3_len(p->vel) * SIM_DT * 1.6f + 0.5f || v3_dot(way, dir) < loose) continue;
        fx_shot(gun, from, to_water(s, eye, v3_mad(eye, way, shot_reach(s, eye, way, most)), 0.6f));
        n++;
    }
    static rng dice = { 5 };
    for (const int want = gun == GUN_SHOTGUN ? 4 : 1; n < want; n++) {
        const float wide = gun == GUN_SHOTGUN ? 0.05f : 0.004f;
        const vec3 way = v3_norm(v3_add(dir, v3(rng_range(&dice, -wide, wide), rng_range(&dice, -wide, wide), rng_range(&dice, -wide, wide))));
        fx_shot(gun, from, to_water(s, eye, v3_mad(eye, way, shot_reach(s, eye, way, most)), 0.6f));
    }
}

static void bolt_fired(const sim *s, int machine, vec3 from, vec3 eye, vec3 dir, float speed) {
    const vec3 end = v3_mad(eye, dir, shot_reach(s, eye, dir, 90)), way = v3_sub(end, from);
    int twin = 1;
    for (int i = 0; i < s->projectile_top && twin; i++) {
        const projectile *p = &s->projectiles[i];
        if (p->used && p->kind == PROJ_PLASMA && (p->from_player == 0) == machine && v3_dist(p->pos, eye) < speed * SIM_DT * 1.6f + 1) twin = 0;
    }
    bolts[bolt_next] = (struct bolt){ from, v3_norm(way), eye, dir, speed, v3_len(way), 0, s->tick, 1, (u8)twin, (u8)machine };
    bolt_next = (bolt_next + 1) % (int)COUNT(bolts);
}
static float beside_way(const struct bolt *k, vec3 pos, float *far) {
    const vec3 to = v3_sub(pos, k->eye);
    *far = v3_dot(to, k->dir);
    return v3_len(v3_mad(to, k->dir, -*far));
}
static void bolt_known(vec3 pos, int machine) {                /* the true one is here */
    float far;
    for (size_t i = 0; i < COUNT(bolts); i++) if (bolts[i].twin && bolts[i].machine == machine && beside_way(&bolts[i], pos, &far) < 0.5f + far * 0.05f && far > -1) { bolts[i].twin = 0; return; }
}
static void bolt_lands(vec3 end, vec3 dir, int machine) {
    const float red[3] = { 20, 4, 3 }, blue[3] = { 5, 10, 22 };
    fx_burst(BURST_ENERGY, end, v3_mul(dir, -1), 0.8f, machine ? 0xff3850ff : 0xffffb050);
    fx_burst(BURST_SMOKE, end, v3(0, 1, 0), 0.12f, 0x50303030);
    fx_flash(end, 7, machine ? red : blue, 0.12f);
}
static void bolts_fly(float dt) {
    for (size_t i = 0; i < COUNT(bolts); i++) {
        struct bolt *k = &bolts[i];
        if (!k->twin) continue;
        const vec3 last = v3_mad(k->from, k->way, k->flown);
        k->flown = minf(k->flown + k->speed * dt, k->reach);
        const vec3 at = v3_mad(k->from, k->way, k->flown);
        fx_bolt(k->machine ? GUN_DRONE : GUN_PLASMA, last, at);
        if (k->flown < k->reach) continue;
        k->twin = 0;
        if (k->machine) bolt_lands(at, k->way, 1);             /* a player's ends with an explosion, which is told */
    }
}

/* Machines and armed people: fire at the barrel and the way to where they aim. A machine's bolt then flies by itself, see loose_frame */
static void creature_shot(const sim *s, const sim_event *e) {
    const creature_def *d = &s->c->creatures[e->id];
    const creature_vis *v = e->index < MAX_CREATURES && creatures[e->index].on ? &creatures[e->index] : 0;
    const vec3 dir = v3_norm(v3_sub(e->pos2, e->pos));
    if (d->attack == ATTACK_BEAM) { fx_muzzle(GUN_DRONE, e->pos, dir, clampf(d->radius * 2, 0.8f, 1.5f)); bolt_fired(s, 1, e->pos, e->pos, dir, 70); return; }
    if (d->attack != ATTACK_GUN) return;
    const fx_gun gun = d->weapon_model < s->c->model_count && strstr(s->c->models[d->weapon_model].id, "shotgun") ? GUN_SHOTGUN : GUN_PISTOL;
    /* It fires as it takes aim: with the arms still down the flash would sit at its knees */
    const vec3 at = v && v->weapon.count && v->muzzle.y > e->pos.y - 0.25f ? v3_mad(v->muzzle, dir, 0.04f) : e->pos;
    fx_muzzle(gun, at, dir, 1.2f);
    tracers(s, gun == GUN_SHOTGUN ? GUN_RIFLE : gun, at, e->pos, dir, 0, NOBODY, maxf(d->attack_range * 1.5f, 20));       /* its shotgun has one ball in it */
}

/* What was flying where something was struck just now: kind + 1, 0 = nothing */
static int flown_into(const sim *s, vec3 pos) {
    for (int i = 0; i < MAX_PROJECTILES; i++)
        if (flying[i].kind && v3_dist(flying[i].pos, pos) < v3_len(flying[i].vel) * SIM_DT * 3 + 0.4f && (!s->projectiles[i].used || s->projectiles[i].kind + 1 != flying[i].kind)) return flying[i].kind;
    return 0;
}
/* An explosion doesn't tell what burst */
static int plasma_burst(const sim *s, vec3 pos) {
    const int seen = flown_into(s, pos) == PROJ_PLASMA + 1;
    for (size_t i = 0; i < COUNT(bolts); i++) {
        struct bolt *k = &bolts[i];
        float far;
        if (!k->used || k->machine || s->tick - k->tick > 90 || beside_way(k, pos, &far) > 0.5f + far * 0.03f || far < 0) continue;
        if (k->twin && k->flown < far) fx_streak(v3_mad(k->from, k->way, k->flown), pos, 0x98ffb050, 0.030f, 14, 0, 0.22f);
        k->used = k->twin = 0;
        return 1;
    }
    return seen;
}

/* Where on a creature's body a line comes in, and the bone there, -1 = it has none */
static vec3 flesh_at(const sim *s, u32 index, vec3 from, vec3 dir, int *which) {
    const creature *k = &s->creatures[index];
    const creature_vis *v = &creatures[index];
    const creature_def *d = &s->c->creatures[k->def];
    const vec3 mid = v3_add(k->body.pos, v3(0, d->height * 0.5f, 0));
    *which = -1;
    /* Flesh is around the bones: the first the line comes to was hit, or else the one it passes closest */
    vec3 bone = mid;
    float off = 1e9f, first = 1e9f, flesh = maxf(d->radius * 0.45f, 0.1f);
    const int skeleton = v->on ? g_assets.models[v->body.v.model].skeleton : -1;
    const int bones = skeleton >= 0 && v->body.slot >= 0 ? (int)g_assets.skeletons[skeleton].bone_count : 0;
    for (int i = 1; i < bones; i++) {
        const vec3 p = v3_add(v->shown, v3_mul(quat_rotate(v->faces, v->body.global[i].pos), v->scale)), to = v3_sub(p, from);
        const float t = v3_dot(to, dir);
        /* legs and jaws only when nothing better is there */
        const float gap = v3_len(v3_mad(to, dir, -t)) + 0.4f * maxf(d->height * 0.35f - (p.y - k->body.pos.y), 0);
        if (t <= 0) continue;
        const float in = gap < flesh ? t - sqrtf(flesh * flesh - gap * gap) : 1e9f;
        if (in < first || (first > 1e8f && gap < off)) { first = in; off = gap; bone = p; *which = i; }
    }
    if (!bones) flesh = maxf(d->radius * 0.6f, d->height * 0.4f);
    const vec3 to = v3_sub(bone, from), on = v3_mad(from, dir, v3_dot(to, dir));
    const float gap = v3_dist(on, bone);
    return gap < flesh ? v3_mad(on, dir, -sqrtf(flesh * flesh - gap * gap)) : v3_mad(v3_mad(bone, v3_norm(v3_sub(on, bone)), flesh * 0.7f), dir, -flesh * 0.7f);
}

static struct { vec3 from, to; u64 tick; } last_beam;
/* Events tell a creature's middle. This finds where on its body the blow or the shot came in, and the way out of the wound */
static vec3 wound(const sim *s, const sim_event *e, vec3 *out) {
    const creature *k = &s->creatures[e->index];
    const creature_def *d = &s->c->creatures[k->def];
    const vec3 mid = v3_add(k->body.pos, v3(0, d->height * 0.5f, 0));
    vec3 from = e->who < MAX_PLAYERS ? eye_of(s, e->who) : v3_add(mid, v3(0, -1, 0)), dir = e->who < MAX_PLAYERS ? look_of_player(s, e->who) : v3(0, 1, 0);
    if (last_beam.tick == s->tick && v3_dist(last_beam.to, mid) < d->radius + d->height) { from = last_beam.from; dir = v3_norm(v3_sub(last_beam.to, from)); }
    else {
        /* A shot that was on its way here: the one that passes closest */
        float best = d->radius + d->height;
        for (int i = 0; i < s->projectile_top; i++) {
            if (!flying[i].kind || !flying[i].from) continue;
            const float speed = v3_len(flying[i].vel);
            const vec3 way = v3_mul(flying[i].vel, 1 / maxf(speed, 0.1f)), to = v3_sub(mid, flying[i].pos);
            const float t = v3_dot(to, way), off = sqrtf(maxf(v3_dot(to, to) - t * t, 0));
            if (t < -d->radius || t > speed * SIM_DT * 3 + d->radius + 0.5f || off >= best) continue;
            best = off; from = v3_mad(flying[i].pos, way, -0.5f); dir = way;
        }
    }
    *out = v3_norm(v3_add(v3_mul(dir, -1), v3(0, 0.35f, 0)));
    int bone;
    return flesh_at(s, e->index, from, dir, &bone);
}

static void creature_struck(const sim *s, const sim_event *e, int machine) {
    if (e->index >= MAX_CREATURES || s->creatures[e->index].def >= s->c->creature_count) return;
    if (e->id == DMG_FIRE) { fx_burst(BURST_SMOKE, e->pos, v3(0, 1, 0), 0.15f, 0x50383838); return; }
    vec3 out;
    const vec3 pos = wound(s, e, &out);
    if (machine) fx_impact(STUFF_METAL, pos, out, 1.2f, 0xff404448);
    else if (e->id == DMG_ENERGY || e->id == DMG_SHOCK) { fx_burst(BURST_SMOKE, pos, out, 0.12f, 0x60282c30); fx_blood(pos, out, 0.4f); }   /* burnt more than cut */
    else fx_blood(pos, out, clampf(0.5f + e->value * 0.02f, 0.5f, 1.4f) * (e->id == DMG_BLUNT ? 0.8f : 1));
}

/* A blow or a bullet on the ground, a wall or a wreck */
static void thing_struck(const sim *s, const sim_event *e, vec3 n) {
    if (e->pos.y < water_level(s) - 0.05f) {                   /* what goes on below is not seen. A shot's splash is made on its way in, see to_water */
        if (e->who < MAX_PLAYERS && v3_dist(e->pos, eye_of(s, e->who)) < 3.5f) (void)to_water(s, eye_of(s, e->who), e->pos, 0.7f);
        return;
    }
    if (flown_into(s, e->pos) == PROJ_FLAME + 1) { fx_burst(BURST_FIRE, v3_mad(e->pos, n, 0.15f), n, 0.5f, 0); return; }
    fx_stuff stuff;
    if (e->kind == EV_HIT_GROUND) {
        const char *how = steps_struck(s, e->pos, e->index, e->id);
        stuff = !strcmp(how, "hit_metal") ? STUFF_METAL : !strcmp(how, "hit_wood") ? STUFF_WOOD : !strcmp(how, "hit_stone") ? STUFF_STONE : STUFF_DIRT;
    } else { const int tier = e->id < s->c->piece_count ? s->c->pieces[e->id].tier : 1; stuff = tier == 0 ? STUFF_WOOD : tier == 2 ? STUFF_STONE : STUFF_METAL; }
    fx_impact(stuff, e->pos, n, 1, stuff == STUFF_DIRT ? ground_color(s, e->pos) : 0);
}

/* What stops a blow or a shot at a tree is wider than its bark */
static vec3 at_bark(const sim *s, const node_spawn *n, vec3 at) {
    const float off = hypotf(at.x - n->pos.x, at.z - n->pos.z), trunk = 0.15f * n->scale;
    if (s->c->models[s->c->nodes[n->type].model].height * n->scale <= 3 || off <= trunk) return at;
    return v3(lerpf(n->pos.x, at.x, trunk / off), at.y, lerpf(n->pos.z, at.z, trunk / off));
}

static void shot_seen(const sim *s, const sim_event *e, int jump);
static void shot_later(const sim *s, const sim_event *e, int jump) {
    const int own = e->who == g.me || e->who == NOBODY, seen = e->kind == EV_CREATURE_ATTACK || (e->index == NONE32 && (!own || scene_outside()));
    if (!seen || late_count == COUNT(late)) { shot_seen(s, e, jump); return; }
    late[late_count].e = *e; late[late_count++].jump = jump;
}
static void late_shots(const sim *s) {
    for (int i = 0; i < late_count; i++) shot_seen(s, &late[i].e, late[i].jump);
    late_count = 0;
}
/* Its fire at the muzzle and its way through the air */
static void shot_seen(const sim *s, const sim_event *e, int jump) {
    const content *c = s->c;
    const vec3 dir = v3_norm(v3_sub(e->pos2, e->pos));
    float size = 1;
    if (e->kind == EV_CREATURE_ATTACK) { creature_shot(s, e); return; }
    if (e->kind == EV_SHOT) {
        const int turret = e->index != NONE32;
        const fx_gun kind = turret ? GUN_RIFLE : gun_of(c, e->id);
        const vec3 out_of = turret ? e->pos : muzzle_of(e->who, e->pos, dir, &size);
        const vec3 at = v3_add(out_of, v3(0, kind == GUN_RAIL ? -0.05f * size : 0, 0));     /* its scope sits high, see hands_tip */
        fx_muzzle(kind, at, dir, size);
        if (kind == GUN_PLASMA) { const float speed = c->items[e->id].stats.v[STAT_velocity]; bolt_fired(s, 0, at, e->pos, dir, speed > 0 ? speed : 300); }
        const float range = turret || e->id >= c->item_count ? 60 : c->items[e->id].stats.v[STAT_range];
        if (kind <= GUN_RAIL) tracers(s, kind, at, e->pos, dir, turret ? 2 : 1, person_of(s, e->who), clampf(range * 1.3f, 20, 160));
        return;
    }
    const int held = e->index == NONE32;
    const fx_gun kind = held ? gun_of(c, e->id) : GUN_LASER;
    const vec3 from = held && !jump ? muzzle_of(e->who, e->pos, dir, &size) : e->pos, end = to_water(s, e->pos, e->pos2, 0);
    if (!jump) fx_muzzle(kind, from, dir, size);
    fx_shot(kind, from, end);
    fx_burst(BURST_ENERGY, end, v3_mul(dir, -1), 0.5f, kind == GUN_TESLA ? 0xffffb090 : 0xff4058ff);
    if (end.y != e->pos2.y) fx_burst(BURST_SMOKE, v3_add(end, v3(0, 0.1f, 0)), v3(0, 1, 0), 0.2f, 0x50e8e8e8);      /* steam */
    const float red[3] = { 16, 3, 2 }, blue[3] = { 6, 8, 20 };
    fx_flash(end, 6, kind == GUN_TESLA ? blue : red, 0.1f);
}

static void on_event(sim *s, const sim_event *e) {
    const content *c = s->c;
    const vec3 up = { 0, 1, 0 }, back = v3_mul(e->who < MAX_PLAYERS ? look_of_player(s, e->who) : look_dir(g.yaw, g.pitch), -1);
    const float near = v3_dist(e->pos, g.eye);
    /* What somebody else does is heard from where they are, and moves neither our hands nor our view */
    const int other = e->who < MAX_PLAYERS && e->who != g.me;
    if (!other) hands_event(s, e);
    if (e->kind == EV_SWING && e->who < MAX_PLAYERS) swung[e->who] = (u8)(1 + (e->index < 252 ? e->index : 0));
    if (other) switch ((event_kind)e->kind) {
    case EV_SWING: sound_at("swing", e->pos, 0.7f, 25); return;
    case EV_PLAYER_HURT:
        if (e->value >= 2) sound_at("hurt", e->pos, 0.9f, 40);
        if (e->value >= 2 && hypotf(e->pos2.x - e->pos.x, e->pos2.z - e->pos.z) > 0.3f) {       /* struck from there, not hunger or a fall */
            const vec3 out = v3_norm(v3(e->pos2.x - e->pos.x, 0.2f, e->pos2.z - e->pos.z));
            fx_blood(v3_mad(v3_add(e->pos, v3(0, s->players[e->who].crouching ? 0.85f : 1.25f, 0)), out, 0.2f), out, 0.7f);
        }
        return;
    case EV_PLAYER_DIED: sound_at("death", e->pos, 1, 60); return;
    case EV_FOOTSTEP: if (!others[e->who].shown) steps_unseen(s, e->who, e->pos, e->value); return;      /* else his feet are heard, see steps.h */
    case EV_JUMP: steps_jump(s, e->who, e->pos); return;
    case EV_LAND: steps_land(s, e->who, e->pos, e->value); return;
    case EV_RELOAD: sound_at("reload", e->pos, 1, 25); return;
    case EV_EAT: sound_at("eat", e->pos, 1, 15); return;
    case EV_DRINK: sound_at("drink", e->pos, 1, 15); return;
    case EV_HEAL: sound_at("heal", e->pos, 1, 15); return;
    case EV_EQUIP: sound_at("equip", e->pos, 0.6f, 12); return;
    case EV_CRAFTED: case EV_CRAFT_FAILED: case EV_PICKUP: case EV_RESEARCHED: case EV_SKILL_UP: case EV_ITEM_BROKE: case EV_DRY_FIRE: return;      /* theirs alone */
    default: break;
    }
    switch ((event_kind)e->kind) {
    case EV_PICKUP: sound("pickup", BUS_SFX, 0.7f); break;
    case EV_CRAFTED: sound("craft_done", BUS_UI, 0.8f); break;
    case EV_CRAFT_FAILED: sound("craft_fail", BUS_UI, 0.8f); break;
    case EV_RESEARCHED: sound("research_done", BUS_UI, 1); break;
    case EV_SKILL_UP: sound("skill_up", BUS_UI, 0.7f); break;
    case EV_ITEM_BROKE: sound("item_break", BUS_SFX, 1); break;
    case EV_SWING: if (e->who == g.me) { swing_t = 0; swing_time = maxf(me()->swing, 0.2f); } sound("swing", BUS_SFX, 0.7f); break;
    case EV_HIT_NODE: {
        const node_def *d = &c->nodes[e->id];
        const int chop = d->tool == TOOL_CHOP, mine = d->tool == TOOL_MINE;
        sound_at(chop ? "chop" : mine ? "mine" : d->tool == TOOL_CUT ? "hit_plant" : d->tool == TOOL_HAMMER || d->tool == TOOL_WIRE ? "hit_metal" : "hit_dirt", e->pos, 1, 60);
        u32 color;
        const fx_stuff stuff = stuff_of_node(d, &color);
        const node_spawn *n = &s->layout->nodes[e->index];
        const int tree = chop && s->c->models[d->model].height * n->scale > 3;
        fx_impact(stuff, chop ? at_bark(s, n, e->pos) : e->pos, v3_norm(v3_add(back, v3(0, 0.4f, 0))), e->value > 0 ? 1.6f : 0.6f, color);     /* a tool that is no good for it only scratches */
        if (tree && leafy(d))
            fx_burst(BURST_LEAVES, v3_add(s->layout->nodes[e->index].pos, v3(0, 1.4f, 0)), up, 0.15f, 0xff34506a);
        break; }
    case EV_NODE_GONE: node_felled(s, e->index, e->who); break;
    case EV_HIT_CREATURE: {
        const int machine = e->index < MAX_CREATURES && s->creatures[e->index].def < c->creature_count && c->creatures[s->creatures[e->index].def].mind == MIND_DRONE;
        creature_struck(s, e, machine);
        sound_at(machine ? "hit_metal" : "hit_flesh", e->pos, 1, 50);
        danger = maxf(danger, 0.8f);
        break; }
    case EV_HIT_PIECE: case EV_HIT_GROUND: {
        const vec3 n = e->kind == EV_HIT_GROUND ? e->pos2 : back;
        thing_struck(s, e, n);
        sound_at(e->kind == EV_HIT_GROUND ? steps_struck(s, e->pos, e->index, e->id) : e->id < c->piece_count && c->pieces[e->id].tier == 0 ? "hit_wood" : e->id < c->piece_count && c->pieces[e->id].tier == 2 ? "hit_stone" : "hit_metal", e->pos, 0.9f, 50);
        break; }
    case EV_CREATURE_DIED: sound_at(creature_sound(&c->creatures[e->id], "die"), e->pos, 1, 70);
        if (c->creatures[e->id].mind == MIND_DRONE) fx_burst(BURST_EXPLOSION, e->pos, up, 0.4f, 0);
        break;
    case EV_CREATURE_CALL: sound_at(creature_sound(&c->creatures[e->id], "call"), v3_add(e->pos, up), 1, 140); break;
    case EV_CREATURE_ATTACK:
        sound_at(creature_sound(&c->creatures[e->id], "attack"), e->pos, 1, 80);
        danger = 1;
        if (e->value > 0) shot_later(s, e, 0);
        break;
    case EV_SHOT: {
        const int turret = e->index != NONE32, gun = turret || e->id >= c->item_count || c->items[e->id].attack == ATTACK_GUN;      /* a turret tells its round */
        const char *name = shot_sound(c, e->id);
        const int mine = e->index == NONE32 && (e->who == g.me || e->who == NOBODY);
        if (mine) { sound(name, BUS_SFX, 1); kick = 1; } else sound_at(e->id < c->item_count ? name : "turret", e->pos, 1, 160);
        if (!mine && e->who < MAX_PLAYERS) other_shot[e->who] = 0.15f;
        if (gun) shot_later(s, e, 0);
        break; }
    case EV_DRY_FIRE: if (e->index == NONE32 && (e->who == g.me || e->who == NOBODY)) sound("dry_fire", BUS_SFX, 1); break;
    case EV_RELOAD: sound("reload", BUS_SFX, 1); break;
    case EV_BEAM: {
        const int held = e->index == NONE32, shield = !held && e->id == NONE16;
        if (shield) {                                          /* it takes the blow at its rim */
            fx_streak(e->pos, e->pos2, 0x60ffc080, 0.05f, 6, 0, 0.18f);
            fx_burst(BURST_ENERGY, e->pos2, back, 0.4f, 0xffffc080);
        } else {
            /* An arc that jumps on to the next one starts there, not at the gun */
            const int jump = held && last_beam.tick == s->tick && v3_dist(last_beam.to, e->pos) < 0.05f;
            if (held && !jump && (e->who == g.me || e->who == NOBODY)) kick = maxf(kick, 0.3f);
            shot_later(s, e, jump);
            last_beam.from = e->pos; last_beam.to = e->pos2; last_beam.tick = s->tick;
        }
        if (e->index == NONE32) sound(shot_sound(c, e->id), BUS_SFX, 0.8f); else sound_at("laser", e->pos, 1, 120);
        break; }
    case EV_EXPLOSION:
        if (plasma_burst(s, e->pos)) fx_burst(BURST_ENERGY, e->pos, up, 2.5f, 0xffffb050);
        else if (e->pos.y < water_level(s) - 0.4f) fx_burst(BURST_SPLASH, v3(e->pos.x, water_level(s), e->pos.z), up, clampf(e->value * 1.2f, 3, 8), 0);
        else fx_burst(BURST_EXPLOSION, e->pos, up, clampf(e->value / 5, 0.4f, 2), 0);
        sound_at("explosion", e->pos, 1, 300);
        shake = maxf(shake, clampf(1.4f - near / (e->value * 5 + 1), 0, 1)); break;
    case EV_PLAYER_HURT: g.hurt = minf(1, g.hurt + 0.25f + e->value * 0.02f); if (e->value >= 2) { sound("hurt", BUS_SFX, 0.9f); shake = maxf(shake, 0.25f); } break;
    case EV_PLAYER_DIED: sound("death", BUS_SFX, 1); break;
    case EV_FOOTSTEP: break;                                   /* one's own feet are heard, see steps.h */
    case EV_JUMP: steps_jump(s, g.me, e->pos); break;
    case EV_LAND: steps_land(s, g.me, e->pos, e->value); land_dip = clampf(e->value * 0.012f, 0, 0.16f); break;
    case EV_SPLASH: sound_at("splash", e->pos, 1, 50); fx_burst(BURST_SPLASH, v3(e->pos.x, SEA_LEVEL + s->weather.flood, e->pos.z), up, 1, 0); break;
    case EV_PIECE_PLACED: sound_at(piece_sound(c, e->id, "build_place"), e->pos, 1, 50); fx_burst(BURST_DUST, e->pos, up, 0.8f, 0x50808890); break;
    case EV_PIECE_REMOVED: sound_at("build_remove", e->pos, 1, 50); fx_burst(BURST_DUST, e->pos, up, 1, 0x50808890); break;
    case EV_PIECE_COLLAPSED: sound_at("build_collapse", e->pos, 1, 120); fx_burst(BURST_DUST, v3_add(e->pos, up), up, 3, 0x80808890); break;
    case EV_PIECE_UPGRADED: sound_at(piece_sound(c, e->id, "build_place"), e->pos, 1, 50); fx_burst(BURST_SPARKS, v3_add(e->pos, up), up, 1, 0xff70c0ff); break;
    case EV_DOOR: sound_at(e->id < c->piece_count && c->pieces[e->id].tier ? e->value > 0 ? "door_metal_open" : "door_metal_close" : e->value > 0 ? "door_open" : "door_close", e->pos, 1, 30); break;
    case EV_SWITCH: sound_at("switch", e->pos, 1, 20); break;
    case EV_LINKED: sound_at("link", e->pos, 1, 20); break;
    case EV_EAT: sound("eat", BUS_SFX, 1); break;
    case EV_DRINK: sound("drink", BUS_SFX, 1); break;
    case EV_HEAL: sound("heal", BUS_SFX, 1); break;
    case EV_EQUIP: sound("equip", BUS_SFX, 0.6f); break;
    case EV_RAID_START: sound("raid_horn", BUS_SFX, 1); danger = 1; break;
    case EV_OBJECTIVE: sound("research_done", BUS_UI, 1); break;
    case EV_GAME_WON: g.won = 0.001f; sound("research_done", BUS_UI, 1); break;
    default: break;
    }
}

/* After a jump the new surroundings must be there at once */
static void arrived(const sim *s) { player_prev = me()->body.pos; eng_gfx_reset_history(); stream_update(s, player_prev, set.view_distance, 1); }

void scene_before_tick(const sim *s) {
    if (v3_dist(player_prev, me()->body.pos) > 5) arrived(s);   /* the console moved you */
    player_prev = me()->body.pos;
    eye_prev = eye_now;
    for (int i = 0; i < MAX_CREATURES; i++) { creatures[i].prev = s->creatures[i].body.pos; creatures[i].prev_yaw = s->creatures[i].yaw; }
    for (int i = 0; i < MAX_PROJECTILES; i++) shot_prev[i] = s->projectiles[i].pos;
    for (int i = 0; i < s->player_top; i++) other_prev[i] = s->players[i].body.pos;
}

void scene_after_tick(sim *s) {
    for (int i = 0; i < s->event_count; i++) if (sim_event_for(s, &s->events[i], g.me)) on_event(s, &s->events[i]);
    eye_now = player_eye(s, g.me).y - me()->body.pos.y;
    if (v3_dist(player_prev, me()->body.pos) > 5) arrived(s);
    /* A share of the nodes each tick, regrowth is slow */
    const int n = s->layout->node_count, part = (int)(s->tick % 16);
    /* Online the event can come before the node's state: the node stays down until the state agrees, at most five seconds */
    for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_NODE_GONE) { const u32 k = s->events[i].index; shown_gone[k] = down_wait[k] = 1; stream_node_down(k, 1); }
    for (int i = part; i < n; i += 16) {
        if (down_wait[i]) {
            if (!s->nodes[i].gone && ++down_wait[i] <= 20) continue;
            down_wait[i] = 0; shown_gone[i] = s->nodes[i].gone; stream_node_down((u32)i, 0);
        } else if (shown_gone[i] != s->nodes[i].gone) { shown_gone[i] = s->nodes[i].gone; stream_node_changed((u32)i); }
    }
}

/* --- per-frame sync --- */
static float turn(float from, float to, float t) {
    const float d = fmodf(to - from + 9 * PI_F, 2 * PI_F) - PI_F;
    return from + d * t;
}

static void pieces_frame(const sim *s, float dt) {
    for (int i = 0; i < MAX_PIECES; i++) {
        const piece *p = &s->pieces[i];
        piece_vis *v = &pieces[i];
        const int used = i < s->piece_top && p->used && p->def != NONE16;
        if (!used) { if (v->v.count) { vis_free(&v->v); links_disturb(v->pos); } v->def = NONE16; continue; }
        const piece_def *d = &s->c->pieces[p->def];
        if (!v->v.count || v->def != p->def || v->pos.x != p->pos.x || v->pos.y != p->pos.y || v->pos.z != p->pos.z || v->yaw != p->yaw) {
            vis_free(&v->v);
            vec3 pos; float yaw;
            piece_pose(p, d, &pos, &yaw);
            stream_clear(p->pos, 2.6f);
            links_disturb(p->pos);
            *v = (piece_vis){ vis_create_content(d->model, pos, yaw, 1, TINT_DEFAULT), p->def, p->open, p->pos, p->yaw, yaw, -1 };
        }
        if (d->shape == SHAPE_DOOR) {
            vec3 pos; float yaw;
            piece_pose(p, d, &pos, &yaw);
            if (fabsf(yaw - v->shown_yaw) > 0.002f) { v->shown_yaw = turn(v->shown_yaw, yaw, minf(dt * 9, 1)); vis_move(&v->v, pos, quat_yaw(v->shown_yaw), 1); }
        }
        const int dark = d->device == DEVICE_LIGHT && p->device != NONE16 && !s->devices[p->device].active;
        const device *const e = p->device != NONE16 ? &s->devices[p->device] : 0;
        int out = 0;                                           /* 1 cold, up to 16 embers that still glow */
        if (e && e->kind == DEVICE_STATION && e->container != NONE16 && d->max_temperature > 0 && d->power >= 0) {
            ray_hit roof;
            if (p->on && e->fuel > 0) v->embers = AFTERGLOW;   /* switched off it keeps its fuel */
            else {
                if (v->embers > 0 && s->weather.rain > 0.05f && !phys_raycast(s->phys, v3_add(p->pos, v3(0, s->c->models[d->model].height + 0.1f, 0)), v3(0, 1, 0), 30, BODY_SOLID, PHYS_NONE, &roof)) v->embers = 0;
                v->embers = maxf(v->embers - dt, 0);
                out = 1 + (int)(v->embers / AFTERGLOW * 15);
            }
        }
        const float state = floorf(p->hp / d->hp * 8) - (dark ? 20 : 0) - (float)(out * 100);
        if (state != v->hp) {                                  /* damaged things look dirty, lamps glow when on */
            v->hp = state;
            const u32 k = (u32)(255 * (dark ? 0.33f : lerpf(0.55f, 1, clampf(p->hp / d->hp, 0, 1))));
            vis_tint(&v->v, 0x80000000u | (u32)out << 24 | k << 16 | k << 8 | k);
        }
    }
}

static void containers_frame(const sim *s) {
    for (int i = 0; i < s->container_top; i++) {
        const container *k = &s->containers[i];
        vis *v = &containers[i];
        if (!k->used || !k->kind) { vis_free(v); continue; }
        if (v->count && container_owner[i] != k->owner) vis_free(v);
        if (!v->count) {
            int model = -1; vec3 pos = k->pos; float yaw = 0;
            if (k->kind == 1 && i < s->layout->loot_count) {
                const loot_spawn *l = &s->layout->loot[i];
                model = s->c->loot[l->table].model; pos = l->pos; yaw = l->yaw;
            } else if (k->owner == NONE32) model = content_find_model(s->c, "corpse_bag");
            else continue;                                     /* creatures show their own body */
            if (v3_dist(pos, g.eye) > 260) continue;
            *v = vis_create_content(model, pos, yaw, 1, TINT_DEFAULT);
            container_looted[i] = 0xff;
            container_owner[i] = k->owner;
        }
        if (container_looted[i] != k->looted) { container_looted[i] = k->looted; vis_tint(v, k->looted ? 0x80808080u : TINT_DEFAULT); }
    }
}

/* Some creatures come in several looks, always the same one for the same creature */
static int creature_model(const sim *s, const creature_def *d, int i) {
    static const char *const looks[] = { "", "_b", "_c" };
    char name[48];
    snprintf(name, sizeof name, "%s%s", s->c->models[d->model].id, looks[((u32)i * 2654435761u >> 8) % 3]);
    const int m = assets_model(name);
    return m >= 0 ? m : g_assets.model_of[d->model];
}

static u32 creature_tint(const creature_def *d, int i) {
    const float shade = 0.86f + 0.14f * (float)(((u32)i * 2246822519u >> 12) % 8) / 7;
    const int plain = d->tint[0] + d->tint[1] + d->tint[2] <= 0;
    u32 tint = 0x80;
    for (int k = 2; k >= 0; k--) tint = tint << 8 | (u32)(clampf(plain ? 1 : d->tint[k], 0, 1) * shade * 255);
    return tint;
}

/* Fills in how a creature moves and returns how it stands. face: what it watches once it knows of it */
static quat creature_motion(const sim *s, const creature *k, const creature_def *d, creature_vis *v, vec3 pos, float yaw, float scale, vec3 face, float dt) {
    rig_motion *m = &v->body.motion;
    const int dead = k->mode == CM_DEAD;
    const float ease = 1 - expf(-dt * 9), slow = 1 - expf(-dt * 5);
    m->walk = d->speed / scale;
    m->run = maxf(d->run_speed, d->speed + 0.5f) / scale;
    m->flying = d->flying;
    const vec3 step = v3_mul(v3_sub(k->body.pos, v->prev), 1 / (SIM_DT * scale));
    gait_follow(m, &v->ease, dead ? v3(0, 0, 0) : step, yaw, k->hp, dt);
    const vec3 to = v3_sub(face, v3_add(pos, v3(0, d->height * 0.85f, 0)));
    const float away = remainderf(atan2f(-to.x, -to.z) - yaw, 2 * PI_F), flat = sqrtf(to.x * to.x + to.z * to.z);
    const int watching = !dead && k->mode >= CM_ALERT && k->mode <= CM_ATTACK && fabsf(away) < 2.2f && flat < 60;
    const float much = k->anim == 3 && !d->flying ? 0.4f : 1;
    v->side = lerpf(v->side, watching ? clampf(away, -1.1f, 1.1f) * much : 0, slow);
    v->up = lerpf(v->up, watching ? clampf(atan2f(to.y, maxf(flat, 0.3f)), -0.6f, 0.5f) * much : 0, slow);
    m->look_yaw = v->side;
    m->look_pitch = v->up;
    /* Teeth and claws square up to whoever they are about to strike, a gun is up while there is somebody to fire at */
    m->armed = d->attack == ATTACK_GUN;
    const float reach = player_active(s, k->target) ? v3_dist(pos, s->players[k->target].body.pos) - d->attack_range : 1e9f;
    m->fight = lerpf(m->fight, !dead && !d->flying && (d->attack_range < 4 || m->armed) && (k->mode == CM_CHASE || k->mode == CM_ATTACK || k->mode == CM_RAID) && k->target_piece == NONE32 && reach < 2.5f, slow);
    /* Four legs and the dead lie along the slope, people stand upright. Not on floors. */
    vec3 up = v3(0, 1, 0);
    if (!d->flying && (dead || skeleton_bone(g_assets.models[v->body.v.model].skeleton, "root") >= 0) && fabsf(pos.y - terrain_height(s->ground, pos.x, pos.z)) < 0.35f && cave_in(s->ground, pos) < 0)
        up = terrain_normal(s->ground, pos.x, pos.z);
    v->slope = v3_norm(v3_lerp(v->slope.y > 0 ? v->slope : up, up, ease));
    /* Runners lean into the curve, drones towards where they drift */
    const vec3 ahead = look_dir(yaw, 0);
    const float drift = step.z * ahead.x - step.x * ahead.z;
    v->drift = lerpf(v->drift, drift, slow);
    const float lean = dead ? 0 : d->flying ? clampf(v->drift * -0.05f, -0.35f, 0.35f) : clampf(v->ease.spin * fabsf(m->speed) * 0.035f, -0.24f, 0.24f);
    const vec3 axis = v3(v->slope.z, 0, -v->slope.x);
    const float tilt = sqrtf(axis.x * axis.x + axis.z * axis.z);
    const quat stand = quat_mul(quat_yaw(yaw), quat_axis(v3(0, 0, 1), lean));
    return tilt > 1e-4f ? quat_mul(quat_axis(v3_mul(axis, 1 / tilt), asinf(minf(tilt, 0.7f))), stand) : stand;
}

/* Teeth and claws start their blow a little out of reach, so the body leaps the rest of the way and back.
   Heads are longer than the bodies that collide, so whoever stands too close is drawn a step back. A low beast keeps
   further off than a tall one: under the lower edge of the screen nobody would see it bite. Such a one jumps at whoever
   it bites, see its clip, and is drawn with its jaws before his face wherever that leaves them: there he sees all of it.
   jaws: how far before where it stands its head was drawn last */
static int jumps(const creature_def *d) { return !d->flying && d->attack_range <= 4 && d->height <= 1.2f; }
static float creature_lunge(const creature *k, const creature_def *d, const rig *body, vec3 pos, float yaw, float scale, vec3 face, float jaws) {
    if (k->mode == CM_DEAD || d->flying || d->attack_range > 4) return 0;
    const float x = face.x - pos.x, z = face.z - pos.z, dist = sqrtf(x * x + z * z);
    if (dist > 6 || dist < 0.01f) return 0;
    const vec3 ahead = look_dir(yaw, 0);
    const float facing = smoothf(0.6f, 0.9f, (ahead.x * x + ahead.z * z) / dist);
    const float blow = k->anim == 3 && k->target_piece == NONE32 ? smoothf(0.1f, 0.3f, k->anim_time) * smoothf(0.75f, 0.4f, k->anim_time) : 0;
    const float gap = dist + g_assets.models[body->v.model].bounds_min[2] * scale - 0.2f - 1.3f * clampf(face.y - pos.y - d->height, 0, 1);
    if (jumps(d)) return facing * lerpf(clampf(gap, -0.6f, 0), clampf(dist - 0.85f - jaws, -0.6f, 1.2f), blow);
    return facing * (clampf(gap - 0.1f, 0, 0.9f) * blow + clampf(gap - 0.2f * blow, -0.6f, 0));
}

/* Its clip jumps as high as his face is on level ground. On a slope he stands higher or lower than that: by so much it
   tips over its hind feet. length: from them to its jaws. dip: how far these are down already as it stands on the slope */
static float creature_tip(const sim *s, const creature *k, const creature_def *d, vec3 pos, float length, float dip) {
    if (k->mode == CM_DEAD || !jumps(d) || k->anim != 3 || k->target_piece != NONE32 || !player_active(s, k->target)) return 0;
    const float blow = smoothf(0.1f, 0.3f, k->anim_time) * smoothf(0.75f, 0.4f, k->anim_time);
    return asinf(clampf((player_eye(s, k->target).y - 0.25f - pos.y - d->height - 0.4f + dip) / maxf(length, 0.5f), -0.5f, 0.5f)) * blow;
}

static void creatures_frame(const sim *s, float alpha, float dt) {
    static u32 frame;
    frame++;
    const vec3 face = player_eye(s, g.me);
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *k = &s->creatures[i];
        creature_vis *v = &creatures[i];
        const vec3 pos = v3_dist(v->prev, k->body.pos) > 5 ? k->body.pos : v3_lerp(v->prev, k->body.pos, alpha);
        const float dist = v3_dist(pos, g.eye);
        const int want = k->used && dist < 320;
        if (v->on && (!want || v->def != k->def)) { rig_free(&v->body); vis_free(&v->weapon); v->on = 0; }
        if (!want) continue;
        const creature_def *d = &s->c->creatures[k->def];
        if (!v->on) {
            if (g_assets.model_of[d->model] == NONE16 || rig_create(&v->body, creature_model(s, d, i), creature_tint(d, i))) continue;
            if (d->weapon_model != NONE16) v->weapon = vis_create_content(d->weapon_model, pos, 0, 1, TINT_DEFAULT);
            v->def = k->def;
            v->on = 1;
            v->ease = (gait_ease){ 0 };
            v->side = v->up = v->drift = v->lunge = v->tip = v->jaws = 0;
            v->slope = v3(0, 0, 0);
            v->body.time = (float)(i % 7) * 0.9f;               /* a herd does not breathe as one */
            v->body.phase = (float)(i % 5) * 0.2f;
            v->body.person.who = (u32)i;                        /* which death, which blow: the same on every screen */
        }
        static const u8 clips[] = { CLIP_IDLE, CLIP_WALK, CLIP_RUN, CLIP_ATTACK, CLIP_HIT, CLIP_DIE };
        const float yaw = turn(v->prev_yaw, k->yaw, alpha), scale = d->scale > 0 ? d->scale : 1;
        const int every = dist < 40 ? 1 : dist < 90 ? 2 : 5;
        const quat stands = creature_motion(s, k, d, v, pos, yaw, scale, face, dt);
        v->lunge = lerpf(v->lunge, creature_lunge(k, d, &v->body, pos, yaw, scale, face, v->jaws), 1 - expf(-dt * (k->mode == CM_DEAD ? 2 : 25)));
        const pak_model *const shape = &g_assets.models[v->body.v.model];
        const vec3 hind = v3(0, 0, shape->bounds_max[2] * 0.55f * scale);
        v->tip = lerpf(v->tip, creature_tip(s, k, d, pos, hind.z - shape->bounds_min[2] * scale, quat_rotate(stands, v3(0, 0, shape->bounds_min[2] * scale)).y * -1), 1 - expf(-dt * 25));
        const quat q = fabsf(v->tip) > 0.002f ? quat_mul(stands, quat_axis(v3(1, 0, 0), v->tip)) : stands;
        const vec3 at = v3_add(v3_mad(pos, look_dir(yaw, 0), v->lunge), v3_sub(quat_rotate(stands, hind), quat_rotate(q, hind)));
        rig_update(&v->body, clips[mini(k->anim, 5)], k->anim_time, dt, at, q, scale, (frame + (u32)i) % (u32)every == 0 || v->body.fade == 0);
        vec3 hp; quat hq;
        v->shown = at; v->faces = q; v->scale = scale;
        const vec3 ahead = look_dir(yaw, 0);
        v->jaws = k->anim == 3 && jumps(d) && !rig_bone(&v->body, "head", at, q, scale, &hp, &hq) ? (hp.x - pos.x) * ahead.x + (hp.z - pos.z) * ahead.z - v->lunge : 0;
        if (v->weapon.count && !rig_bone(&v->body, "grip_r", at, q, scale, &hp, &hq)) {
            const pak_model *const w = &g_assets.models[v->weapon.model];
            vis_move(&v->weapon, hp, hq, 1);
            v->muzzle = v3_add(hp, quat_rotate(hq, v3(0, w->bounds_max[1] * 0.7f, w->bounds_min[2])));
        }
        steps_creature(s, (u32)i, &(step_body){ .r = &v->body, .feet = at, .yaw = yaw, .who = (u32)i, .grounded = k->body.grounded, .still = k->mode == CM_DEAD }, dt);
        if (k->burn > 0) fx_fire(v3_add(pos, v3(0, d->height * 0.4f, 0)), 0.8f, dt);
        if (d->mind == MIND_DRONE && k->mode != CM_DEAD) loop_want(LOOP_DRONE, pos);
    }
}

static int missile_model(const sim *s, int kind, u16 item) {
    static int arrow = -2, spear;
    if (arrow == -2) { arrow = content_find_model(s->c, "ammo_arrow"); spear = content_find_model(s->c, "wpn_spear_stone"); }
    return item < s->c->item_count ? s->c->items[item].model : kind == PROJ_SPEAR ? spear : arrow;
}
static float missile_tip(int content_model) {                  /* from its origin to its point */
    const u16 m = content_model >= 0 ? g_assets.model_of[content_model] : NONE16;
    return m == NONE16 ? 0.4f : -g_assets.models[m].bounds_min[2];
}
static quat missile_faces(vec3 vel) { return quat_mul(quat_yaw(atan2f(-vel.x, -vel.z)), quat_axis(v3(1, 0, 0), atan2f(vel.y, hypotf(vel.x, vel.z)))); }

static void missile_landed(const sim *s, int kind, u16 item, vec3 pos, vec3 vel) {
    const float speed = v3_len(vel), reach = speed * SIM_DT * 3 + 0.3f;
    if (speed < 8 || v3_dist(pos, g.eye) > 120) return;
    const vec3 dir = v3_mul(vel, 1 / speed);
    ray_hit hit;
    const int solid = phys_raycast(s->phys, pos, dir, reach, BODY_SOLID, PHYS_NONE, &hit), model = missile_model(s, kind, item);
    struct landing l = { .used = 1, .item = item, .into = OFF_HARD, .hit = hit.pos, .bone = -1 };
    float near = solid ? hit.t : reach;
    int met = solid;
    for (int i = 0; i < s->creature_top; i++) {
        const creature *k = &s->creatures[i];
        if (!k->used || !creatures[i].on) continue;
        const creature_def *d = &s->c->creatures[k->def];
        const vec3 to = v3_sub(v3_add(k->body.pos, v3(0, d->height * 0.5f, 0)), pos);
        const float t = clampf(v3_dot(to, dir), 0, reach), r = maxf(d->radius, d->height * 0.5f) + 0.1f;
        if (t - r > near || v3_len(v3_mad(to, dir, -t)) > r) continue;
        near = t - r; met = 1;
        l.creature = (u32)i;
        l.into = d->mind == MIND_DRONE ? OFF_HARD : INTO_FLESH;
    }
    if (!met) return;                                          /* a person, or its time was up */
    if (l.into == INTO_FLESH) l.hit = flesh_at(s, l.creature, v3_mad(pos, dir, -1), dir, &l.bone);
    else if (solid && near == hit.t && (item >= s->c->item_count || s->c->items[item].damage_type != DMG_BLUNT)) switch (hit.kind) {
    case BODY_TERRAIN: { const ground on = terrain_ground(s->ground, hit.pos.x, hit.pos.z); l.into = on == GROUND_ROCK || on == GROUND_RUBBLE ? OFF_HARD : INTO_GROUND; break; }
    case BODY_NODE:
        if (hit.owner >= (u32)s->layout->node_count || s->c->nodes[s->layout->nodes[hit.owner].type].tool != TOOL_CHOP) break;
        l.into = INTO_WOOD;
        l.hit = at_bark(s, &s->layout->nodes[hit.owner], l.hit);
        break;
    case BODY_PIECE: l.into = hit.owner < (u32)s->piece_top && s->pieces[hit.owner].used && s->c->pieces[s->pieces[hit.owner].def].tier == 0 ? INTO_WOOD : OFF_HARD; break;
    default: break;
    }
    /* A flat shot into the ground turns up a little, or the grass would hide it */
    vec3 way = dir;
    if (l.into == INTO_GROUND && way.y > -0.45f) { const float flat = 0.893f / maxf(hypotf(way.x, way.z), 0.01f); way = v3(way.x * flat, -0.45f, way.z * flat); }
    l.at = (xform){ v3_mad(l.hit, way, (kind == PROJ_SPEAR ? 0.16f : 0.09f) - missile_tip(model)), missile_faces(way) };
    if (l.into == INTO_FLESH) {
        const creature_vis *v = &creatures[l.creature];
        const xform body = l.bone < 0 ? (xform){ v->shown, v->faces } : mul((xform){ v->shown, v->faces }, (xform){ v3_mul(v->body.global[l.bone].pos, v->scale), v->body.global[l.bone].rot });
        l.at = mul(inv(body), l.at);
    }
    struct landing *const to = &landings[landing_next];
    landing_next = (landing_next + 1) % (int)COUNT(landings);
    vis_free(&to->v);
    *to = l;
    if (l.into != OFF_HARD && model >= 0) to->v = vis_create_content(model, l.at.p, 0, 1, TINT_DEFAULT);
}
/* Where it is now, or that it is over. What the game left there to be picked up takes its place */
static void landings_frame(const sim *s, float dt) {
    for (size_t n = 0; n < COUNT(landings); n++) {
        struct landing *l = &landings[n];
        if (!l->used) continue;
        l->age += dt;
        int over = l->age > (l->into == INTO_FLESH ? 90 : 25);
        if (!l->settled) {
            for (int i = 0; i < MAX_DROPS && !over; i++) {
                const drop *d = &s->drops[i];
                if (!d->used || d->stack.item != l->item || g.time - lying[i].seen > 1 || v3_dist(d->pos, l->hit) > 1.5f) continue;
                if (l->into == INTO_GROUND && !lying[i].stands && d->stack.count == 1) { lying[i].stands = 1; lying[i].hit = d->pos; lying[i].at = l->at; vis_move(&drops[i], l->at.p, l->at.q, 1); }
                over = 1;
            }
            if (!over && l->age > (s->rules.online ? 0.5f : 0)) {
                l->settled = 1;
                if (l->into == INTO_GROUND || l->into == OFF_HARD) { fx_impact(STUFF_WOOD, l->hit, v3(0, 1, 0), 0.7f, 0); over = 1; }
            }
        }
        xform at = l->at;
        if (l->into == INTO_FLESH && !over) {
            const creature_vis *v = &creatures[l->creature];
            if (!v->on || !s->creatures[l->creature].used) over = 1;
            else at = mul(l->bone < 0 ? (xform){ v->shown, v->faces } : mul((xform){ v->shown, v->faces }, (xform){ v3_mul(v->body.global[l->bone].pos, v->scale), v->body.global[l->bone].rot }), at);
        }
        if (over) { vis_free(&l->v); l->used = 0; } else if (l->v.count) vis_move(&l->v, at.p, at.q, 1);
    }
}

/* What a shot that is gone ran into: an arrow sticks, a bullet may glance off metal and rock */
static void shot_ended(const sim *s, int i, int kind, vec3 pos, vec3 vel) {
    if (kind == PROJ_ARROW || kind == PROJ_SPEAR) missile_landed(s, kind, flying[i].item, pos, vel);
    if (kind == PROJ_PLASMA && v3_dist(pos, g.eye) < 120) {    /* burns out on whatever stopped it, be it a body */
        ray_hit wall;
        const float reach = v3_len(vel) * SIM_DT * 2 + 0.3f;
        const vec3 dir = v3_norm(vel);
        const int solid = phys_raycast(s->phys, pos, dir, reach, BODY_SOLID, PHYS_NONE, &wall);
        const vec3 end = solid ? v3_mad(wall.pos, wall.normal, 0.04f) : v3_mad(pos, dir, reach * 0.3f);
        bolt_lands(end, dir, !flying[i].from);
        return;
    }
    if ((kind != PROJ_ARROW && kind != PROJ_BULLET && kind != PROJ_SPEAR) || v3_dist(pos, g.eye) > 120) return;
    ray_hit hit;
    const float speed = v3_len(vel);
    if (speed < 1 || !phys_raycast(s->phys, pos, v3_mul(vel, 1 / speed), speed * SIM_DT * 2 + 0.3f, BODY_SOLID, PHYS_NONE, &hit)) return;
    if (kind != PROJ_BULLET) { sound_at("arrow_hit", hit.pos, 0.9f, 45); return; }
    const int hard = hit.kind == BODY_PROP || (hit.kind == BODY_TERRAIN && terrain_ground(s->ground, hit.pos.x, hit.pos.z) == GROUND_ROCK) ||
                     (hit.kind == BODY_PIECE && hit.owner < (u32)s->piece_top && s->pieces[hit.owner].used && s->c->pieces[s->pieces[hit.owner].def].tier > 0);
    static u32 shot;
    const float slant = 1 + v3_dot(v3_mul(vel, 1 / speed), hit.normal);        /* 0 straight on, 1 grazing */
    if (hard && (hash_u32(++shot * 31 + (u32)i) & 255) < 40 + 150 * slant) sound_at("ricochet", hit.pos, 0.8f, 90);
}

/* The crown and the trunk hit the ground: dust along the whole length, needles from the living */
#define FALL_TIME 1.655f                                    /* when the angle in loose_frame has come to its end */
static void faller_lands(const sim *s, const faller *f) {
    const float height = g_assets.models[f->v.model].bounds_max[1] * f->scale;
    if (v3_dist(f->pos, g.eye) > 110) return;
    for (int i = 0; i < 9; i++) {
        const float along = height * (0.12f + 0.1f * (float)i), aside = i & 1 ? 0.35f : -0.35f;
        vec3 at = v3_add(f->pos, v3(sinf(f->dir) * along + cosf(f->dir) * aside, 0, cosf(f->dir) * along - sinf(f->dir) * aside));
        at.y = terrain_height(s->ground, at.x, at.z) + 0.15f;
        fx_burst(BURST_DUST, at, v3(0, 1, 0), 0.4f, (ground_color(s, at) & 0xffffff) | 0x70000000);
        if (f->leafy && i > 2) fx_burst(BURST_LEAVES, v3_add(at, v3(0, -0.7f, 0)), v3(0, 1, 0), 0.3f, 0xff34506a);
    }
    shake = maxf(shake, 0.5f * (1 - v3_dist(f->pos, g.eye) / (height + 8)));
}

static vis drop_shown(const content *c, u16 item, vec3 pos, float yaw) {
    const u16 id = c->items[item].model, model = id < c->model_count ? g_assets.model_of[id] : NONE16;
    return model == NONE16 ? (vis){ 0 } : vis_create(assets_carried(model), pos, quat_yaw(yaw), 1, TINT_DEFAULT);
}

/* On what is below it, along the slope. The game keeps a drop 5 cm above that */
static void drop_lay(const sim *s, int i) {
    const drop *d = &s->drops[i];
    const pak_model *m = &g_assets.models[drops[i].model];
    const vec3 up = d->pos.y < terrain_height(s->ground, d->pos.x, d->pos.z) + 0.1f && cave_in(s->ground, d->pos) < 0 ? terrain_normal(s->ground, d->pos.x, d->pos.z) : v3(0, 1, 0);
    quat q = quat_mul(quat_between(v3(0, 1, 0), up), quat_yaw((float)i));
    /* Weapons and tools lie on their side, everything else as it is made */
    if (!strncmp(m->name, "tool_", 5) || !strncmp(m->name, "wpn_", 4)) q = quat_mul(q, quat_axis(v3(0, 0, 1), 1.45f));
    float low = 1e9f;
    for (int k = 0; k < 8; k++) low = minf(low, v3_dot(up, quat_rotate(q, v3(k & 1 ? m->bounds_max[0] : m->bounds_min[0], k & 2 ? m->bounds_max[1] : m->bounds_min[1], k & 4 ? m->bounds_max[2] : m->bounds_min[2]))));
    const vec3 mid = quat_rotate(q, worn_middle(&drops[i], 0.5f)), flat = v3_mad(mid, up, -v3_dot(mid, up));
    vis_move(&drops[i], v3_sub(v3_mad(d->pos, up, -0.055f - low), flat), q, 1);
}

static void loose_frame(const sim *s, float alpha, float dt) {
    static float fall[MAX_DROPS]; static vec3 laid[MAX_DROPS];
    for (int i = 0; i < MAX_DROPS; i++) {
        const drop *d = &s->drops[i];
        if (drops[i].count && (!d->used || drop_item[i] != d->stack.item)) vis_free(&drops[i]);
        const float speed = d->used ? v3_len(d->vel) : 0;
        if (d->used && fall[i] > 1.5f && speed < fall[i] * 0.4f && v3_dist(d->pos, g.eye) < 25) sound_at("drop", d->pos, clampf(fall[i] * 0.16f, 0.25f, 0.8f), 25);
        fall[i] = speed;
        if (!d->used) continue;
        if (!drops[i].count) { drops[i] = drop_shown(s->c, d->stack.item, d->pos, (float)i); drop_item[i] = d->stack.item; lying[i].stands = 0; lying[i].count = 0; laid[i].y = -1e9f; }
        if (d->stack.count != lying[i].count) { if (d->stack.count > lying[i].count) lying[i].seen = g.time; lying[i].count = d->stack.count; }      /* one more fell onto the pile */
        const int fell = lying[i].stands && v3_dist(d->pos, lying[i].hit) > 0.7f;       /* what it stood in is gone */
        if (fell) lying[i].stands = 0;
        if (drops[i].count && !lying[i].stands && (fell || v3_dist(d->pos, laid[i]) > 1e-3f)) { drop_lay(s, i); laid[i] = d->pos; }
    }
    static int models[PROJ_FIRE + 1]; static int ready;
    if (!ready) {
        ready = 1;
        for (size_t i = 0; i < COUNT(models); i++) models[i] = -1;
        models[PROJ_ROCKET] = content_find_model(s->c, "item_rocket");
        models[PROJ_GRENADE] = content_find_model(s->c, "wpn_grenade"); models[PROJ_MOLOTOV] = content_find_model(s->c, "wpn_molotov"); models[PROJ_MINE] = content_find_model(s->c, "wpn_mine");
    }
    for (int i = 0; i < MAX_PROJECTILES; i++) {
        const projectile *p = &s->projectiles[i];
        if (shots[i].count && (!p->used || shot_kind[i] != p->kind || flying[i].item != p->item)) vis_free(&shots[i]);
        if (flying[i].kind && (!p->used || p->kind + 1 != flying[i].kind)) { shot_ended(s, i, flying[i].kind - 1, flying[i].pos, flying[i].vel); flying[i].kind = 0; }
        if (!p->used) continue;
        const int fresh = !flying[i].kind || v3_dist(flying[i].pos, p->pos) > v3_len(p->vel) * dt * 3 + 1;     /* another one may have the slot at once */
        const vec3 at = fresh || v3_dist(shot_prev[i], p->pos) > 8 ? p->pos : v3_lerp(shot_prev[i], p->pos, alpha), dir = v3_norm(p->vel);
        /* It leaves the eye, but is seen to leave the barrel: moved there at first, and on its true way after some metres */
        const u32 who = p->from_player == 1 ? person_slot(s, p->owner) : NOBODY;
        const vec3 eye = who < MAX_PLAYERS ? eye_of(s, who) : at;
        if (fresh) {
            float size;
            const int near_by = who < MAX_PLAYERS && v3_dist(at, eye) < 4 && p->kind != PROJ_GRENADE && p->kind != PROJ_MOLOTOV && p->kind != PROJ_MINE && p->kind != PROJ_FIRE;
            const vec3 out = near_by ? v3_sub(muzzle_of(who, eye, dir, &size), eye) : v3(0, 0, 0);
            flying[i].ahead = v3_dot(out, dir);
            flying[i].aside = v3_mad(out, dir, -flying[i].ahead);
            /* What is thrown or shot from a string passes the hand to the right of the eye and below it */
            if (near_by && who == g.me && !scene_outside() && (p->kind == PROJ_ARROW || p->kind == PROJ_SPEAR))
                flying[i].aside = quat_rotate(quat_mul(quat_yaw(g.eye_yaw), quat_axis(v3(1, 0, 0), g.eye_pitch)), v3(0.05f, -0.12f, 0)), flying[i].ahead = 0;
            flying[i].from = p->from_player;
            if (p->kind == PROJ_PLASMA) bolt_known(p->pos, !p->from_player);
        }
        const float flown = v3_dist(at, eye), out = maxf(flown - flying[i].ahead, 0);
        const vec3 pos = v3_mad(v3_mad(at, flying[i].aside, clampf(1 - flown / 14, 0, 1)), dir, maxf(flying[i].ahead - flown, 0)), last = fresh ? pos : flying[i].shown;
        flying[i].kind = (u8)(p->kind + 1); flying[i].item = p->item; flying[i].pos = p->pos; flying[i].vel = p->vel; flying[i].shown = pos;
        const int missile = p->kind == PROJ_ARROW || p->kind == PROJ_SPEAR, model = missile ? missile_model(s, p->kind, p->item) : p->kind <= PROJ_FIRE ? models[p->kind] : -1;
        const vec3 seen_to = p->kind == PROJ_BULLET || p->kind == PROJ_FIRE || p->kind == PROJ_MINE ? pos : to_water(s, last, pos, p->kind == PROJ_FLAME || p->kind == PROJ_PLASMA ? 0 : missile ? 0.8f : 1.6f);
        const int below = pos.y < water_level(s);
        if (!shots[i].count && model >= 0) { shots[i] = vis_create_content(model, pos, 0, 1, TINT_DEFAULT); shot_kind[i] = p->kind; }
        if (shots[i].count) {
            const float flat = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
            const quat faces = flat + fabsf(p->vel.y) > 0.1f ? missile_faces(p->vel) : quat_yaw((float)i);
            const quat q = p->kind == PROJ_ROCKET ? quat_mul(faces, quat_yaw(PI_F / 2)) : faces;     /* its model lies along +x, as in the hand */
            /* What leaves the own hand must not fill the view */
            const int thrown = missile || p->kind == PROJ_ROCKET || p->kind == PROJ_GRENADE || p->kind == PROJ_MOLOTOV || p->kind == PROJ_MINE;
            const float near = thrown && !g.third_person && p->from_player && who == g.me && flat > 0.1f ? smoothf(0.4f, 1.5f, v3_dist(pos, player_eye(s, g.me))) : 1;
            vis_move(&shots[i], pos, q, maxf(near, 0.01f));
        }
        /* Bullets are too fast to be followed: their tracers were drawn when they were fired */
        if (below && last.y < water_level(s)) continue;        /* nothing burns or shows down there */
        if (p->kind == PROJ_PLASMA) fx_bolt(p->from_player ? GUN_PLASMA : GUN_DRONE, last, seen_to);
        if (missile && v3_dot(p->vel, p->vel) > 25) fx_missile(last, seen_to, dir, missile_tip(model), flown);
        if (p->kind == PROJ_ROCKET && !below) fx_rocket(last, pos, dir, dt);
        if (p->kind == PROJ_FLAME) { if (below) fx_burst(BURST_SMOKE, v3_add(seen_to, v3(0, 0.15f, 0)), v3(0, 1, 0), 0.1f, 0x40e8e8e8); else fx_jet(pos, p->vel, out, dt); }
        if (p->kind == PROJ_FIRE || p->kind == PROJ_MOLOTOV) fx_fire(pos, p->kind == PROJ_FIRE ? 1.6f : 0.2f, dt);
    }
    bolts_fly(dt);
    landings_frame(s, dt);
    for (size_t i = 0; i < COUNT(fallers); i++) {
        faller *f = &fallers[i];
        if (!f->v.count) continue;
        const float before = f->t;
        f->t += dt;
        if (before < FALL_TIME && f->t >= FALL_TIME) faller_lands(s, f);
        const float a = minf(f->t * f->t * 0.55f, PI_F * 0.48f), sink = maxf(f->t - 4, 0) * 0.5f;
        vis_move(&f->v, v3_add(f->pos, v3(0, -sink, 0)), quat_mul(quat_axis(v3(cosf(f->dir), 0, -sinf(f->dir)), a), quat_yaw(f->yaw)), f->scale);
        if (f->t > 6) vis_free(&f->v);
    }
}

static int light_count; static eng_light lights[512];
static void light_add(vec3 pos, float radius, float r, float green, float b) {
    if (light_count < (int)COUNT(lights) && radius > 0) lights[light_count++] = (eng_light){ { pos.x, pos.y, pos.z }, radius, { r, green, b }, 0 };
}
static int light_order(const void *a, const void *b) {
    const eng_light *x = a, *y = b;
    const float dx = v3_dist(v3(x->pos[0], x->pos[1], x->pos[2]), g.eye) - x->radius, dy = v3_dist(v3(y->pos[0], y->pos[1], y->pos[2]), g.eye) - y->radius;
    return dx > dy ? 1 : dx < dy ? -1 : 0;
}

static void devices_frame(const sim *s, float dt) {
    for (int i = 0; i < s->device_top; i++) {
        const device *d = &s->devices[i];
        if (!d->used || d->piece >= MAX_PIECES || !s->pieces[d->piece].used) continue;
        const piece *p = &s->pieces[d->piece];
        const piece_def *def = &s->c->pieces[p->def];
        const float dist = v3_dist(p->pos, g.eye);
        const float h = s->c->models[def->model].height;
        if (dist > 160) continue;
        const vec3 top = v3_add(p->pos, v3(0, h, 0));
        if (!d->active) {                                      /* a last thread of smoke over the embers */
            const float left = pieces[d->piece].embers / AFTERGLOW;
            if (left > 0 && dist < DISTANT) fx_smoke(def->station == STATION_CAMPFIRE ? v3_add(p->pos, v3(0, 0.3f, 0)) : top, 0.5f, dt * 0.6f * left, (u32)(0x48 * left) << 24 | 0x505054);
            continue;
        }
        const vec3 mid = v3_add(p->pos, v3(0, h * 0.5f, 0));
        const int fire = def->station == STATION_CAMPFIRE || def->station == STATION_KILN || def->station == STATION_FORGE;
        if (def->light_radius > 0) {
            const float flicker = fire || strstr(def->id, "oil") ? 0.85f + 0.15f * sinf(g.time * 11 + (float)i) * sinf(g.time * 7.3f + (float)i * 2) : 1;
            const int lamp = def->device == DEVICE_LIGHT && !strstr(def->id, "oil"), flood = lamp && def->light_radius > 20;
            const float k = flood ? 90 : lamp ? 20 : 11 * flicker;
            /* Lamps shine from in front of their housing, or the wall behind them stays dark */
            light_add(v3_add(p->pos, yaw_rotate(v3(0, fire ? 0.6f : h * 0.85f, lamp ? -0.4f : 0), p->yaw)), def->light_radius, def->light_color[0] * k, def->light_color[1] * k, def->light_color[2] * k);
        }
        if (d->kind == DEVICE_STATION) {
            if (def->station == STATION_CAMPFIRE) { if (dist < DISTANT) fx_fire(v3_add(p->pos, v3(0, 0.15f, 0)), 1, dt); loop_want(LOOP_FIRE, p->pos); }
            else if (fire) { if (dist < DISTANT) fx_smoke(top, 1, dt, 0x60383838); loop_want(LOOP_FORGE, p->pos); }
            else loop_want(LOOP_MACHINE, p->pos);
            if (def->station == STATION_ARC_FURNACE && dist < 40) fx_burst(BURST_SPARKS, mid, v3(0, 1, 0), 3 * dt, 0xffffc090);
        }
        if (d->kind == DEVICE_GENERATOR) { if (dist < DISTANT) fx_smoke(top, 0.8f, dt, 0x70303030); loop_want(LOOP_GENERATOR, p->pos); }
        if (d->kind == DEVICE_WIND) loop_want(LOOP_TURBINE, top);
        if (d->kind == DEVICE_PUMP) loop_want(LOOP_PUMP, p->pos);
        if (d->kind == DEVICE_REACTOR || d->kind == DEVICE_SHIELD) loop_want(LOOP_HUM, p->pos);
        if (d->kind == DEVICE_ALARM && raid_near(s, p->pos)) loop_want(LOOP_ALARM, p->pos);
    }
}

/* --- the player's own body and hands --- */
static human_state human_of(const sim *s, const player *p, vec3 feet, float alpha) {
    const item_stack *h = &p->bag[p->hotbar];
    human_state st = { .pos = feet, .vel = p->body.vel, .yaw = p->yaw, .pitch = p->pitch, .hp = p->life.health, .held = stack_empty(h) ? NONE16 : h->item,
        .airborne = !p->body.grounded && fabsf(p->body.vel.y) > 1.5f, .crouching = p->crouching, .draw = maxf(p->draw, 0), .aiming = p->draw > 0, .empty = !stack_empty(h) && !h->charge, .dead = p->life.dead,
        .look = p->look, .sprinting = p->sprinting, .in_water = p->in_water, .asleep = p->life.sleeping, .hits = p->hits, .hit_from = p->hit_from, .doing = p->doing, .doing_arg = p->doing_arg };
    if (p->doing) st.doing_time = maxf((float)(i64)(s->tick - p->doing_since) + alpha, 0) * SIM_DT;
    if (p->doing == DOING_EMOTE && p->doing_arg >= EMOTE_COUNT) st.doing_arg = 0;      /* a server may say anything */
    if (player_rests(p)) st.yaw = p->seat_yaw;
    for (int i = 0; i < WEAR_COUNT; i++) st.worn[i] = stack_empty(&p->worn[i]) ? NONE16 : p->worn[i].item;
    return st;
}

int scene_outside(void) { const player *p = me(); return g.third_person || p->life.dead || p->life.sleeping || p->doing == DOING_EMOTE || player_rests(p); }

static void self_frame(const sim *s, vec3 feet, float alpha, float dt) {
    const player *p = me();
    const item_stack *h = &p->bag[p->hotbar];
    const int item = stack_empty(h) ? NONE16 : h->item;
    swing_t = minf(1, swing_t + dt / swing_time);
    kick = maxf(0, kick - dt * 7);
    land_dip = maxf(0, land_dip - dt * 0.5f);
    if (scene_outside()) {
        const item_def *d = item == NONE16 ? 0 : &s->c->items[item];
        human_state st = human_of(s, p, feet, alpha);
        if (!player_rests(p)) st.yaw = g.yaw;
        st.pitch = p->life.sleeping ? 0 : g.pitch;
        st.talk = online_talks(g.me);
        st.swinging = swing_t < 1 && !swung[g.me]; st.blow = swung[g.me]; swung[g.me] = 0;
        st.shooting = kick > 0;
        st.aiming |= g.aiming && d && d->attack > ATTACK_MELEE;
        hands_hide();
        human_show(&self, s->c, &st, dt, 1);
        steps_own(s, &self.body, self.walks ? self.stood.p : feet, self.walks ? self.faces : st.yaw, self.walks, dt);
        if (item != NONE16 && !strcmp(s->c->models[d->model].id, "tool_torch") && self.tip_shown && !p->life.dead) fx_torch(self.tip, p->body.vel, 0.6f, dt);
        return;
    }
    if (self.shown) human_free(&self);
    steps_own(s, 0, feet, g.yaw, 0, dt);
    const float speed = sqrtf(p->body.vel.x * p->body.vel.x + p->body.vel.z * p->body.vel.z);
    const hands_view v = { .speed = speed, .bob_phase = bob_phase, .bob = minf(bob_amount, 1.2f) * 0.7f, .zoom = zoom, .dip = land_dip, .building = g.building,
        .hidden = g.scope > 0.5f || (!set.hud && item == NONE16) };      /* a clean picture */
    hands_frame(s, &v, dt);
    const item_stack *held_now = &me()->bag[me()->hotbar];
    vec3 tip;
    if (hands_tip(&tip)) fx_follow(tip);
    if (!stack_empty(held_now) && strcmp(s->c->models[s->c->items[held_now->item].model].id, "tool_torch") == 0 && hands_tip(&tip)) fx_torch(tip, me()->body.vel, 0.6f, dt);
}

/* --- a crowd to measure with: people in rows ahead of where the player stood, some walking, some armed --- */
enum { CROWD_MAX = 128 };
static human crowd[CROWD_MAX];
static int crowd_count;
static u32 crowd_bones;                                                 /* the most a frame sent */
static u32 crowd_seed;
static vec3 crowd_at;
static float crowd_yaw, crowd_time;
static vec3 crowd_head[CROWD_MAX];
static u16 crowd_gear[WEAR_COUNT], crowd_held; static u8 crowd_alike;

void scene_crowd_gear(const u16 *gear, u16 held) {
    crowd_held = held;
    crowd_alike = gear != 0;
    if (gear) memcpy(crowd_gear, gear, sizeof crowd_gear);
}

void scene_crowd(int count, u32 seed) {
    crowd_seed = seed;
    crowd_count = attached ? clampi(count, 0, CROWD_MAX) : 0;
    for (int i = crowd_count; i < CROWD_MAX; i++) human_free(&crowd[i]);
    crowd_bones = 0;
    if (!crowd_count) return;
    crowd_at = me()->body.pos;
    crowd_yaw = g.yaw;
    crowd_time = 0;
}

static void crowd_frame(const sim *s, float dt) {
    static u32 frame;
    static u16 wear[WEAR_COUNT][16], held[32];
    static int wears[WEAR_COUNT], helds, listed;
    if (!crowd_count) return;
    if (!listed) {
        listed = 1;
        for (int i = 0; i < s->c->item_count; i++) {
            const item_def *d = &s->c->items[i];
            if (d->model == NONE16 || g_assets.model_of[d->model] == NONE16) continue;
            if (d->wear < WEAR_COUNT && wears[d->wear] < 16) wear[d->wear][wears[d->wear]++] = (u16)i;
            if (d->attack != ATTACK_NONE && d->attack != ATTACK_THROW && helds < 32) held[helds++] = (u16)i;
        }
    }
    frame++;
    crowd_time += dt;
    const int cols = crowd_count <= 40 ? 10 : 16;
    const vec3 ahead = look_dir(crowd_yaw, 0), right = v3(cosf(crowd_yaw), 0, -sinf(crowd_yaw));
    const float scope = tanf(g.fov * PI_F / 360) / tanf(29 * PI_F / 180);
    for (int i = 0; i < crowd_count; i++) {
        const u32 h = hash_u32((u32)i + 77 + crowd_seed * 1000);
        const int does = (int)(h % 8);                          /* 0..3 walks, 4 runs, 5 stands, 6 aims, 7 crouches */
        const float speed = does < 4 ? 1.5f : does == 4 ? 4.5f : 0, r = does == 4 ? 3.0f : 1.2f;
        const float a = crowd_time * speed / r + (float)(h >> 8 & 255) * 0.0246f;
        human_state st = { .hp = 100, .look = hash_u32(h) % LOOK_DRAWN | LOOK_DRAWN, .held = crowd_held != NONE16 ? crowd_held : helds && h >> 16 & 3 ? held[(h >> 18) % (u32)helds] : NONE16, .aiming = does == 6, .crouching = does == 7 };
        st.pos = v3_add(v3_mad(v3_mad(crowd_at, ahead, 14 + (float)(i / cols) * 1.7f), right, ((float)(i % cols) - (float)(cols - 1) * 0.5f) * 1.5f),
                        speed > 0 ? v3(cosf(a) * r, 0, sinf(a) * r) : v3(0, 0, 0));
        st.pos.y = terrain_height(s->ground, st.pos.x, st.pos.z);
        st.vel = v3(-sinf(a) * speed, 0, cosf(a) * speed);
        st.yaw = speed > 0 ? atan2f(-st.vel.x, -st.vel.z) : crowd_yaw + PI_F + (float)(h >> 4 & 15) * 0.1f - 0.75f;
        for (int w = 0; w < WEAR_COUNT; w++) {
            const u32 k = hash_u32(h + (u32)w);
            st.worn[w] = crowd_alike ? crowd_gear[w] : wears[w] && k % 10 < 7 ? wear[w][(k >> 8) % (u32)wears[w]] : NONE16;
        }
        human_show(&crowd[i], s->c, &st, dt, human_due(&crowd[i], v3_dist(st.pos, g.eye) * scope, (u32)i, frame));
        crowd_head[i] = v3_add(st.pos, v3(0, st.crouching ? 1.25f : 1.75f, 0));
    }
    eng_skin_usage u;
    eng_skin_usage_get(&u);
    if (u.bones > crowd_bones) crowd_bones = u.bones;
}

void scene_crowd_print(void) {
    if (!crowd_count) return;
    static u32 meshes[CROWD_MAX * 128];
    u32 parts = 0, out = 0, posed = 0, vertices = 0, shared = 0, lacking = 0;
    const eng_scene *es = eng_scene_get();
    for (int i = 0; i < crowd_count; i++) {
        const human *h = &crowd[i];
        const rig *of[4 + WEAR_COUNT] = { &h->body, &h->hair, &h->jeans, &h->held };
        for (int w = 0; w < WEAR_COUNT; w++) { of[4 + w] = &h->worn[w]; lacking += h->worn_item[w] != NONE16 && !h->worn[w].v.count; }
        for (int k = 0; k < 4 + WEAR_COUNT; k++) for (u32 p = 0; p < of[k]->v.count; p++) {
            const pak_part *part = &g_assets.parts[g_assets.models[of[k]->v.model].first_part + p];
            const u32 mesh = es->mesh[of[k]->v.base + p];
            if (of[k]->out >> p & 1) { out++; continue; }
            if (mesh == ENG_NO_MESH) { lacking++; continue; }
            parts++;
            if (part->skin_first != NONE32) { posed++; vertices += part->vertex_count; continue; }
            u32 at = 0;                                     /* rigid ones are drawn together with their like */
            while (at < shared && meshes[at] != mesh) at++;
            if (at == shared && shared < COUNT(meshes)) meshes[shared++] = mesh;
        }
    }
    char line[240];
    snprintf(line, sizeof line, "crowd: %d people of %u parts, %u more left out; %u posed with %u vertices, a draw each, and %u others that share %u draws; %u parts lacking; at most %u of %d bones a frame",
             crowd_count, parts, out, posed, vertices, parts - posed, shared, lacking, crowd_bones, ENG_MAX_BONES);
    console_print("%s", line);
    log_msg("%s", line);
}

/* Where the heads of others are on the screen right now, for their names. The measuring crowd stands in for people in ui.demo */
static vec3 person_head[MAX_PLAYERS]; static u8 person_here[MAX_PLAYERS];
int scene_person(u32 who, vec3 *head) {
    if (who >= MAX_PLAYERS || !person_here[who]) return 0;
    *head = person_head[who];
    return 1;
}
static void person_at(u32 who, const human *h, const human_state *st) {
    person_here[who] = h->shown && !st->dead;
    person_head[who] = v3_add(st->pos, v3(0, st->crouching ? 1.25f : 1.75f, 0));
}
/* What somebody carries, as the others see it: the torch burns, and what shines lights the ground around him */
static void carried_frame(const sim *s, const human *h, const player *p, vec3 feet, float dist, float dt) {
    const item_stack *const held = &p->bag[p->hotbar % HOTBAR];
    item_stats st;
    float shine = 0;
    if (p->life.dead || dist > 160) return;
    if (!stack_empty(held)) { stack_stats(s->c, held, &st); shine = st.v[STAT_light]; }
    for (int i = 0; i < WEAR_COUNT; i++) if (!stack_empty(&p->worn[i])) { stack_stats(s->c, &p->worn[i], &st); shine = maxf(shine, st.v[STAT_light]); }
    const int torch = !stack_empty(held) && !strcmp(s->c->models[s->c->items[held->item].model].id, "tool_torch");
    if (torch && h->tip_shown && dist < DISTANT) fx_torch(h->tip, p->body.vel, 0.6f, dt);
    if (shine <= 0) return;
    const float k = torch ? 26 * (0.85f + 0.15f * sinf(g.time * 13 + feet.x) * sinf(g.time * 7 + feet.z)) : 26;
    light_add(torch && h->tip_shown ? v3_add(h->tip, v3(0, 0.12f, 0)) : v3_add(feet, v3_mad(v3(0, 1.4f, 0), look_dir(p->yaw, 0), 0.6f)), shine * 1.5f, k, k * (torch ? 0.55f : 0.95f), k * (torch ? 0.22f : 0.85f));
}

/* Everybody else: the same body the third-person view shows of oneself */
static void others_frame(const sim *s, float alpha, float dt) {
    static u32 frame;
    frame++;
    const float scope = tanf(g.fov * PI_F / 360) / tanf(29 * PI_F / 180);        /* through a scope the far ones are near */
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        human *const h = &others[i];
        const player *const p = &s->players[i];
        const int here = i != g.me && (int)i < s->player_top && player_active(s, i);
        const vec3 feet = here ? (v3_dist(other_prev[i], p->body.pos) > 5 ? p->body.pos : v3_lerp(other_prev[i], p->body.pos, alpha)) : v3(0, 0, 0);
        const float dist = here ? v3_dist(feet, g.eye) : 0;
        person_here[i] = 0;
        if (!here || dist > 320) { if (h->shown) human_free(h); if ((int)i < crowd_count && i != g.me) { person_here[i] = 1; person_head[i] = crowd_head[i]; } continue; }
        human_state st = human_of(s, p, feet, alpha);
        st.talk = online_talks(i);
        st.swinging = p->swing > 0 && !swung[i]; st.blow = swung[i]; swung[i] = 0;
        st.shooting = other_shot[i] > 0; other_shot[i] = maxf(0, other_shot[i] - dt);
        st.aiming |= online_aiming(i) && st.held != NONE16 && s->c->items[st.held].attack > ATTACK_MELEE;
        human_show(h, s->c, &st, dt, human_due(h, dist * scope, i, frame));
        steps_player(s, i, &(step_body){ .r = &h->body, .feet = h->walks ? h->stood.p : feet, .yaw = h->walks ? h->faces : st.yaw, .who = p->look, .grounded = h->walks || p->body.grounded, .crouching = p->crouching,
                                        .still = st.dead || (!h->walks && (st.asleep || player_rests(p))) }, dt);
        person_at(i, h, &st);
        carried_frame(s, h, p, feet, dist, dt);
    }
}

static void ghost_frame(const sim *s) {
    const int show = g.building && g.build_tool == BUILD_PLACE && g.build_def >= 0;
    const int model = show ? s->c->pieces[g.build_def].model : -1;
    if (model != ghost_model) { vis_free(&ghost); ghost_model = model; if (show) ghost = vis_create_content(model, v3(0, -1000, 0), 0, 1, TINT_INDOOR); }
    if (!show) return;
    build_snap(s, g.me, g.build_def, player_eye(s, g.me), look_dir(g.yaw, g.pitch), g.build_yaw, &g.ghost);
    /* Shown through the pose a real piece would get, doors turn about their hinge */
    piece fake = { .def = (u16)g.build_def, .used = 1, .pos = g.ghost.pos, .yaw = g.ghost.yaw };
    vec3 pos; float yaw;
    piece_pose(&fake, &s->c->pieces[g.build_def], &pos, &yaw);
    vis_move(&ghost, pos, quat_yaw(yaw), 1.003f);
    vis_tint(&ghost, !g.ghost.ok ? 0x246070ff : cost_lacks(s, s->c->pieces[g.build_def].cost, s->c->pieces[g.build_def].cost_count) ? 0x2440b8ff : 0x24a0ff90);      /* red, amber while something is missing, green */
}

/* --- weather and light --- */
static void ease(float *v, float to, float t) { *v += (to - *v) * t; }

static void env_frame(const sim *s, float dt, int snap) {
    eng_env *e = eng_env_get();
    const float t = snap ? 1 : 1 - expf(-dt * 0.7f);
    static const weather none = { .cloud = 0.35f, .wind = 4 };
    const weather *w = s ? &s->weather : &none;
    const double time = s ? s->time : DAY_SECONDS * 0.405;
    const float h = sun_height(time);
    vec3 dir = sun_direction(time);
    const float gloom = clampf(maxf(w->cloud * w->cloud, maxf(w->rain, maxf(w->dust, w->snow))), 0, 1);
    static const float fogs[BIOME_COUNT] = { 0.0016f, 0.0011f, 0.0026f, 0.0010f, 0.0052f, 0.0010f };
    static const float murk[BIOME_COUNT] = { 0.35f, 0.4f, 0.5f, 0.1f, 0.95f, 0.3f };
    static const float tints[BIOME_COUNT][3] = { { 0.97f, 1, 1.02f }, { 1.05f, 0.99f, 0.9f }, { 0.98f, 1, 0.96f }, { 0.94f, 0.99f, 1.06f }, { 0.97f, 1.03f, 0.9f }, { 1.03f, 1, 0.93f } };
    static const float hazes[BIOME_COUNT][3] = { { 0.62f, 0.7f, 0.76f }, { 0.78f, 0.68f, 0.55f }, { 0.62f, 0.67f, 0.66f }, { 0.72f, 0.79f, 0.88f }, { 0.55f, 0.62f, 0.45f }, { 0.74f, 0.72f, 0.62f } };
    const biome b = s ? terrain_biome(s->ground, g.eye.x, g.eye.z) : BIOME_COAST;

    /* One shadow-casting light: the sun, handed over to the moon while both are too weak to notice */
    const int sun = h > -0.03f;
    const float low = 1 - smoothf(0.02f, 0.45f, h);
    if (sun) {
        const float k = 17 * smoothf(-0.03f, 0.3f, h) * (1 - 0.9f * gloom);
        const float haze = w->dust;
        e->sun_color[0] = k; e->sun_color[1] = k * lerpf(0.93f, 0.52f, low) * (1 - 0.15f * haze); e->sun_color[2] = k * lerpf(0.83f, 0.22f, low) * (1 - 0.45f * haze);
        vec3 l = dir;
        l.y = maxf(l.y, 0.06f);
        l = v3_norm(l);
        eng_sun_set((const float[3]){ l.x, l.y, l.z });
    } else {
        /* The moon is up early and well above the horizon: a low one leaves the ground in the dark and all in long
           shadows. It lights the ground the same all night, however high it stands */
        const vec3 moon = v3_norm(v3(-dir.x, clampf(-dir.y, 0.6f, 0.75f), -dir.z + 0.3f));
        const float k = 0.7f * smoothf(-0.03f, -0.14f, h) * (1 - 0.85f * gloom) * 0.85f / moon.y;
        e->sun_color[0] = k * 0.62f; e->sun_color[1] = k * 0.78f; e->sun_color[2] = k * 1.1f;
        eng_sun_set((const float[3]){ moon.x, moon.y, moon.z });
    }
    e->sky_sun[0] = dir.x; e->sky_sun[1] = dir.y; e->sky_sun[2] = dir.z;
    e->stars = smoothf(-0.02f, -0.2f, h) * (1 - gloom);
    /* With the sun low and gone the sky lights the ground more than its picture says: dusk is not darker than night,
       and by night what the moon does not reach is still seen, the own hands too */
    e->ambient = 1 + 2.5f * smoothf(0.3f, -0.2f, h);
    ease(&e->fog_density, fogs[b] + w->rain * 0.0035f + w->dust * 0.035f + w->snow * 0.022f + (w->kind == WEATHER_OVERCAST ? 0.001f : 0) + 0.0015f * low, t);
    ease(&e->fog_falloff, lerpf(b == BIOME_MARSH ? 0.09f : 0.025f, 0.006f, maxf(w->dust, w->snow)), t);
    e->fog_base = 0;
    const float dusty[3] = { 0.86f, 0.56f, 0.3f }, grey[3] = { 0.62f, 0.66f, 0.7f };
    for (int i = 0; i < 3; i++) {
        ease(&e->fog_color[i], lerpf(lerpf(hazes[b][i], grey[i], gloom), dusty[i], w->dust), t);
        ease(&e->tint[i], lerpf(tints[b][i], i == 0 ? 1.1f : i == 1 ? 1 : 0.8f, w->kind == WEATHER_HEAT_WAVE ? w->intensity : w->dust), t);
    }
    e->tint_strength = 1;
    ease(&e->cloud_cover, clampf(w->cloud, 0, 1), t);
    ease(&e->cloud_dark, clampf(maxf(w->rain, w->acid) * 0.9f + w->snow * 0.4f, 0, 1), t);
    e->wind[0] = -sinf(w->wind_yaw); e->wind[1] = -cosf(w->wind_yaw);
    ease(&e->wind_strength, clampf(w->wind / 14, 0.1f, 2.2f), t);
    e->water_level = SEA_LEVEL + w->flood;
    ease(&e->wave_height, clampf(w->wind / 11, 0.15f, 2), t);
    ease(&e->water_murk, murk[b], t);
    e->rain = clampf(maxf(w->rain, w->acid), 0, 1); e->snow = w->snow; e->dust = w->dust;
    ease(&e->wetness, maxf(w->rain, w->acid), t * (e->rain > 0.1f ? 0.25f : 0.05f) * 1.0f + (snap ? 1 : 0) * 0.0f);
    const float air = s ? air_temperature(w, b, s->time, g.eye.y) : 15;
    ease(&e->snow_cover, clampf(maxf(w->snow, smoothf(-3, -16, air) * 0.7f), 0, 1), t * 0.12f);
    if (snap) { e->wetness = e->rain; e->snow_cover = clampf(maxf(w->snow, smoothf(-3, -16, air) * 0.7f), 0, 1); }
    e->exposure = 0; e->saturation = 1.04f; e->vignette = 0.16f; e->grain = 0.22f;
    if (s) {                                                   /* the body shows in the picture */
        const survival *l = &me()->life;
        const float weak = 1 - smoothf(5, 40, l->health);
        e->saturation -= 0.6f * weak + 0.25f * smoothf(30, 90, l->radiation);
        e->vignette += 0.5f * weak + g.hurt * 0.5f + (l->sleeping ? 0.7f : 0);
        e->grain += smoothf(20, 90, l->radiation) * 4;
        if (l->sleeping) e->exposure = -1.5f;                /* dark, but one sees where one lies */
    }
    /* Lightning during heavy rain */
    static float flash, wait = 9, thunder = -1;
    static rng sky = { 4242 };
    flash = maxf(0, flash - dt * 4);
    if (w->rain > 0.55f && w->wind > 9 && (wait -= dt) < 0) { wait = rng_range(&sky, 7, 26); flash = 1; thunder = rng_range(&sky, 0.6f, 3.5f); }
    if (thunder > 0 && (thunder -= dt) <= 0) sound("thunder", BUS_AMBIENT, 1);
    e->flash = flash * flash;
}

static void roof_frame(const sim *s) {
    float *roof = eng_roof_get();
    static u32 next;
    const int cx = (int)floorf(g.eye.x / 0.75f), cz = (int)floorf(g.eye.z / 0.75f);
    for (int i = 0; i < 96; i++, next = (next + 1) & 1023) {
        const int x = cx - 16 + (((int)(next & 31) - (cx - 16)) & 31), z = cz - 16 + (((int)(next >> 5) - (cz - 16)) & 31);
        ray_hit hit;
        const float top = g.eye.y + 30;
        const int any = phys_raycast(s->phys, v3(((float)x + 0.5f) * 0.75f, top, ((float)z + 0.5f) * 0.75f), v3(0, -1, 0), 60, BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP), PHYS_NONE, &hit);
        roof[next] = any ? hit.pos.y : -1e9f;
    }
}

/* The air of the caves around: there the engine leaves the ground out */
static int hollows_off;
void scene_hollows(int on) { hollows_off = !on; }
static void hollows_frame(const sim *s) {
    static cave_box air[ENG_MAX_HOLLOWS]; static eng_hollow sent[ENG_MAX_HOLLOWS]; static int had;
    /* As far as their models are drawn: a mouth without its rock around it is a dark patch on the hill */
    const int n = s && !hollows_off ? caves_air(s->ground, g.eye, clampf(set.view_distance, 300, 600), air, ENG_MAX_HOLLOWS) : 0;
    if (!n && !had) return;
    /* Half a metre deeper than the air: what lies on the floor takes the light of its underside from below it */
    for (int i = 0; i < n; i++) sent[i] = (eng_hollow){ { air[i].center.x, air[i].center.y - 0.25f, air[i].center.z }, air[i].sin, { air[i].half.x, air[i].half.y + 0.25f, air[i].half.z }, air[i].cos };
    eng_hollows_set(sent, (u32)n);
    had = n;
}

/* Where something is built close to the ground, no grass may stick through. Twice a second, for 90 m around. */
static void cover_frame(const sim *s, float dt) {
    enum { CELLS = 256, REACH = 90 };
    static u32 next[CELLS * CELLS / 32], bodies[8192];
    static float wait;
    if ((wait -= dt) > 0) return;
    wait = 0.5f;
    memset(next, 0, sizeof next);
    const int n = phys_sphere(s->phys, g.eye, REACH, BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP), bodies, COUNT(bodies));
    for (int i = 0; i < n; i++) {
        const phys_body *b = phys_get(s->phys, bodies[i]);
        for (int k = 0; b && k < b->box_count; k++) {
            const box *o = &b->boxes[k];
            const vec3 mid = v3_add(b->pos, v3_mul(yaw_rotate(o->center, b->yaw), b->scale)), half = v3_mul(o->half, b->scale);
            const float land = terrain_height(s->ground, mid.x, mid.z), low = mid.y - half.y - land;
            /* Whole roofs count too: what is under them is a room */
            if (low > (half.x * half.z > 2 ? 9 : 1.5f) || mid.y + half.y < land + 0.03f || minf(half.x, half.z) < 0.2f) continue;
            const float c = cosf(b->yaw), si = sinf(b->yaw), rim = 0.2f, r = hypotf(half.x, half.z) + rim;
            for (int z = (int)floorf((mid.z - r) / 0.75f); z <= (int)floorf((mid.z + r) / 0.75f); z++)
                for (int x = (int)floorf((mid.x - r) / 0.75f); x <= (int)floorf((mid.x + r) / 0.75f); x++) {
                    const float dx = ((float)x + 0.5f) * 0.75f - mid.x, dz = ((float)z + 0.5f) * 0.75f - mid.z;
                    if (fabsf(dx * c - dz * si) > half.x + rim || fabsf(dx * si + dz * c) > half.z + rim) continue;
                    next[(z & 255) * 8 + (x & 255) / 32] |= 1u << (x & 31);
                }
        }
    }
    /* Nor through what lies there to be picked up: it would not be seen */
    const int plants = phys_sphere(s->phys, g.eye, 40, BODY_BIT(BODY_NODE), bodies, COUNT(bodies));
    for (int i = 0; i < plants; i++) {
        const phys_body *b = phys_get(s->phys, bodies[i]);
        if (!b || b->box_count || !s->c->nodes[s->layout->nodes[b->owner].type].pickup) continue;
        for (int k = 0; k < 9; k++) {
            const int x = (int)floorf(b->pos.x / 0.75f) + k % 3 - 1, z = (int)floorf(b->pos.z / 0.75f) + k / 3 - 1;
            if (hypotf(((float)x + 0.5f) * 0.75f - b->pos.x, ((float)z + 0.5f) * 0.75f - b->pos.z) < 0.8f) next[(z & 255) * 8 + (x & 255) / 32] |= 1u << (x & 31);
        }
    }
    links_cover(next);
    memcpy(eng_cover_get(), next, sizeof next);
}

/* --- overlays --- */
static void draw_box(vec3 pos, float yaw, float scale, const box *b, u32 color) {
    vec3 k[8];
    for (int i = 0; i < 8; i++) {
        const vec3 l = v3(b->center.x + (i & 1 ? b->half.x : -b->half.x), b->center.y + (i & 2 ? b->half.y : -b->half.y), b->center.z + (i & 4 ? b->half.z : -b->half.z));
        k[i] = v3_add(pos, v3_mul(yaw_rotate(l, yaw), scale));
    }
    for (int i = 0; i < 8; i++) for (int j = 1; j < 8; j <<= 1) if (!(i & j)) scene_line(k[i], k[i | j], color, 0.01f);
}
static void overlays(const sim *s) {
    if (g.debug_boxes) {
        static u32 found[512];
        const int n = phys_sphere(s->phys, g.eye, 18, ~0u, found, 512);
        for (int i = 0; i < n; i++) { const phys_body *b = phys_get(s->phys, found[i]); if (b) for (int k = 0; k < b->box_count; k++) draw_box(b->pos, b->yaw, b->scale, &b->boxes[k], b->kind == BODY_PIECE ? 0xff60ff60 : b->kind == BODY_CREATURE ? 0xff6060ff : 0xffffa040); }
    }
    static const u32 colors[] = { 0xff30c8ff, 0xffffb040, 0xff60e080 };
    const int tool = g.building ? (int)g.build_tool - BUILD_LINK_POWER : -1;
    const int linking = tool >= 0 && tool <= LINK_ITEM;
    if (g.debug_nets || linking) links_show(s, g.debug_nets ? -1 : tool);
    if (linking && g.link_from != NONE32 && g.link_from < (u32)s->device_top && s->devices[g.link_from].used)
        scene_line(v3_add(s->pieces[s->devices[g.link_from].piece].pos, v3(0, 0.6f, 0)), me()->target.pos, colors[tool], 0.02f);
    if (g.debug_ai) for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *c = &s->creatures[i];
        if (!c->used) continue;
        const vec3 head = v3_add(c->body.pos, v3(0, 2, 0));
        static const u32 modes[] = { 0xff808080, 0xffc0c0c0, 0xff40e0ff, 0xff4080ff, 0xff2020ff, 0xffffc040, 0xff40ffc0, 0xffff40ff, 0xff000000 };
        scene_line(c->body.pos, v3_add(head, v3(0, 6, 0)), modes[c->mode], 0.03f);
        scene_line(head, c->goal, modes[c->mode], 0.015f);
    }
}

static void lights_frame(const sim *s) {
    if (s) {
        const item_stack *h = &me()->bag[me()->hotbar];
        item_stats st;
        float shine = 0;
        if (!stack_empty(h)) { stack_stats(s->c, h, &st); shine = st.v[STAT_light]; }
        for (int i = 0; i < WEAR_COUNT; i++) if (!stack_empty(&me()->worn[i])) { stack_stats(s->c, &me()->worn[i], &st); shine = maxf(shine, st.v[STAT_light]); }
        if (shine > 0) {
            vec3 at = v3_add(v3_mad(g.eye, look_dir(g.eye_yaw, g.eye_pitch), 1.5f), v3(0, 0.15f, 0)), tip;
            const int torch = !stack_empty(h) && strstr(s->c->items[h->item].id, "torch");
            /* Hands are drawn closer to the eye than they are, their light should not be */
            if (torch && hands_tip(&tip)) at = v3_add(v3_mad(g.eye, v3_sub(tip, g.eye), 1.7f), v3(0, 0.12f, 0));
            const float k = torch ? 26 * (0.85f + 0.15f * sinf(g.time * 13) * sinf(g.time * 7)) : 26;
            light_add(at, shine * 1.5f, k, k * (torch ? 0.55f : 0.95f), k * (torch ? 0.22f : 0.85f));
        }
    }
    /* What glows in the caves: faint, so that one finds the way on from where the daylight ends, and no more */
    for (int i = 0; s && i < s->ground->cave_count; i++) {
        const cave *c = &s->ground->caves[i];
        if (v3_dist(c->pos, g.eye) > 90) continue;
        const cave_shape *sh = cave_shape_of(c);
        for (int k = 0; k < sh->spot_count; k++)
            if (sh->spots[k].use == CAVE_LIGHT) light_add(v3_add(c->pos, yaw_rotate(v3_add(sh->spots[k].pos, v3(0, 0.35f, 0)), c->yaw)), 4.5f, 0.3f, 0.9f, 0.65f);
    }
    light_count += fx_lights(lights + light_count, (int)COUNT(lights) - light_count);
    if (light_count > 250) { qsort(lights, (size_t)light_count, sizeof *lights, light_order); light_count = 250; }
    eng_lights_set(lights, (u32)light_count);
    light_count = 0;
}

/* How much of the way from a to b runs through leaves, in metres. Only trunks have a body: a crown is taken as a cylinder */
static float leaves_between(const sim *s, vec3 a, vec3 b, const u32 *bodies, int n) {
    enum { STEPS = 12 };
    float inside = 0;
    for (int i = 0; i < n; i++) {
        const phys_body *const body = phys_get(s->phys, bodies[i]);
        const node_spawn *const at = &s->layout->nodes[body->owner];
        const node_def *const d = &s->c->nodes[at->type];
        const model_def *const m = &s->c->models[d->model];
        if (s->nodes[body->owner].gone || (d->tool != TOOL_CHOP && d->tool != TOOL_CUT) || m->height * at->scale < 1.2f) continue;
        const float r = m->radius * at->scale * 0.9f, low = at->pos.y + (m->height * at->scale > 4 ? 0.8f : 0), high = at->pos.y + m->height * at->scale;
        for (int k = 1; k <= STEPS; k++) {
            const vec3 p = v3_lerp(a, b, (float)k / STEPS);
            if (p.y > low && p.y < high && hypotf(p.x - at->pos.x, p.z - at->pos.z) < r) inside += k == STEPS ? 1.5f : v3_dist(a, b) / STEPS;
        }
    }
    return inside;
}

/* From where the dead are seen: from behind and above, unless a wall or leaves are in the way there. Looked for once, he lies still */
static void dead_view(const sim *s, vec3 head, float yaw, float *turn, float *pitch, float *far_) {
    u32 bodies[96];
    const int n = phys_sphere(s->phys, head, 11, BODY_BIT(BODY_NODE), bodies, COUNT(bodies));
    static const float pitches[] = { -0.55f, -0.9f, -0.3f, -1.25f }, distances[] = { 4.4f, 3.2f, 2.2f };
    float best = 1e9f;
    for (int i = 0; i < 12; i++) for (size_t j = 0; j < COUNT(pitches); j++) for (size_t k = 0; k < COUNT(distances); k++) {
        const float t = (float)(i & 1 ? -(i + 1) / 2 : (i + 1) / 2) * PI_F / 6;
        const vec3 back = v3_mul(look_dir(yaw + t, pitches[j]), -1);
        ray_hit hit;
        float d = distances[k];
        if (phys_raycast(s->phys, head, back, d + 0.3f, BODY_SOLID, PHYS_NONE, &hit)) d = maxf(hit.t - 0.3f, 0.3f);
        const vec3 eye = v3_mad(head, back, d);
        if (eye.y < terrain_floor(s->ground, eye) + 0.4f) continue;
        const float cost = 3 * leaves_between(s, head, eye, bodies, n) + 1.5f * (4.4f - d) + 0.35f * fabsf(t) + (float)j * 0.4f;
        if (cost < best) { best = cost; *turn = t; *pitch = pitches[j]; *far_ = distances[k]; }
    }
}

/* How much of the sky is seen from the eye: under a roof one look a frame, each another way, evened out over a second */
static float sky_seen(const sim *s, float dt) {
    static float seen = 1, turn;
    float now = 1;
    if (me()->life.sheltered || is_sheltered(s, me()->body.pos)) {
        turn = fmodf(turn + 0.618034f, 64);
        const float up = fmodf(turn * 7.31f, 1), flat = sqrtf(1 - up * up), way = turn * 2 * PI_F;
        ray_hit hit;
        now = phys_raycast(s->phys, g.eye, v3(cosf(way) * flat, up, sinf(way) * flat), 40, BODY_SOLID, PHYS_NONE, &hit) ? 0 : 1;
    }
    seen += (now - seen) * minf(dt * 3, 1);
    return seen;
}

void scene_frame(sim *s, float alpha, float dt) {
    g.hurt = maxf(0, g.hurt - dt * 1.2f);
    static int was;
    const int snap = was != (s != 0) || attached != s;
    was = s != 0;
    if (!s) {                                                  /* title: a slow look over the drowned coast */
        g.eye = v3(0, 5.5f, 0);
        g.eye_yaw = 1.45f + sinf(g.time * 0.03f) * 0.18f;
        g.eye_pitch = 0.03f;
        g.fov = 58;
        env_frame(0, dt, snap);
    } else {
        const player *p = me();
        const vec3 feet = v3_lerp(player_prev, p->body.pos, alpha);
        const float speed = sqrtf(p->body.vel.x * p->body.vel.x + p->body.vel.z * p->body.vel.z);
        const float moving = p->body.grounded ? clampf(speed / 5, 0, 1.3f) : 0;
        bob_amount += (moving - bob_amount) * minf(dt * 8, 1);
        bob_phase = steps_own_bob();
        shake = maxf(0, shake - dt * 1.6f);
        const float bob = set.head_bob * bob_amount * 0.6f;         /* the feet are quick, a wider bob would shake */
        g.eye = v3_add(feet, v3(sinf(bob_phase * 0.5f) * 0.02f * bob * cosf(g.yaw), lerpf(eye_prev, eye_now, alpha) + sinf(bob_phase) * 0.026f * bob - land_dip, -sinf(bob_phase * 0.5f) * 0.02f * bob * sinf(g.yaw)));
        g.eye_yaw = g.yaw + shake * shake * sinf(g.time * 47) * 0.04f;
        g.eye_pitch = clampf(g.pitch + shake * shake * sinf(g.time * 39 + 1) * 0.04f, -1.55f, 1.55f);
        if (scene_outside()) {
            g.eye_yaw += g.third_angle;
            const int dead = p->life.dead || p->life.sleeping;                     /* from above, clear of the bags of those who fell here before */
            static int lies; static float turn, down = -0.55f, far_ = 4.4f, yaw_then;
            if (!p->life.dead) { lies = 0; turn = 0; down = -0.55f; far_ = 4.4f; }
            else if (!lies) { lies = 1; yaw_then = g.yaw; dead_view(s, v3_add(feet, v3(0, 1.5f, 0)), g.yaw + g.third_angle, &turn, &down, &far_); }
            if (p->life.dead) { g.eye_yaw = yaw_then + g.third_angle + turn; g.eye_pitch = down; }
            else if (dead) g.eye_pitch = minf(g.eye_pitch, down);
            const vec3 back = v3_mul(look_dir(g.eye_yaw, g.eye_pitch), -1);
            ray_hit hit;
            float d = dead ? far_ : 3.4f;
            const float aside = dead || g.third_angle != 0 ? 0 : 0.35f;
            const vec3 from = v3_add(dead ? v3_add(feet, v3(0, 1.7f, 0)) : g.eye, v3(cosf(g.yaw) * aside, 0.15f - (0.35f - aside), -sinf(g.yaw) * aside));
            if (phys_raycast(s->phys, from, back, d, BODY_SOLID, p->seat && p->seat <= (u32)s->piece_top ? s->pieces[p->seat - 1].body : PHYS_NONE, &hit)) d = maxf(hit.t - 0.25f, 0.3f);
            g.eye = v3_mad(from, back, d);
            g.eye.y = maxf(g.eye.y, terrain_floor(s->ground, g.eye) + 0.2f);
        }
        const item_stack *h = &p->bag[p->hotbar];
        float want = 1;
        if (!stack_empty(h) && g.aiming && !g.win && !g.console) { item_stats st; stack_stats(s->c, h, &st); const u8 a = s->c->items[h->item].attack; if (a > ATTACK_MELEE) want = maxf(st.v[STAT_zoom], 1.25f); }
        zoom += (want - zoom) * minf(dt * 12, 1);
        g.scope = smoothf(1.9f, 2.3f, zoom);
        g.fov = 2 * atanf(tanf(set.fov * PI_F / 360) / zoom) * 180 / PI_F + bob_amount * (p->sprinting ? 3.0f : 0);
        env_frame(s, dt, snap);
        stream_update(s, g.eye, set.view_distance, 0);
        pieces_frame(s, dt);
        containers_frame(s);
        creatures_frame(s, alpha, dt);
        swim_frame(dt);
        devices_frame(s, dt);
        links_frame(s, g.freeze ? 0 : dt);
        self_frame(s, feet, alpha, dt);
        crowd_frame(s, dt);
        others_frame(s, alpha, dt);
        late_shots(s);
        loose_frame(s, alpha, dt);                             /* what flies leaves the hands as they are now */
        ghost_frame(s);
        roof_frame(s);
        cover_frame(s, dt);
        overlays(s);
    }
    hollows_frame(s);
    const eng_env *e = eng_env_get();
    fx_open(s ? sky_seen(s, dt) : 1);
    fx_frame(g.eye, v3(e->wind[0] * e->wind_strength, 0, e->wind[1] * e->wind_strength), g.freeze ? 0 : dt);
    lights_frame(s);
    const eng_camera cam = { { g.eye.x, g.eye.y, g.eye.z }, g.eye_yaw, g.eye_pitch, g.fov * PI_F / 180, 0.02f };   /* close enough for a stock at the cheek */
    eng_camera_set(&cam);
    audio_listener(g.eye, g.eye_yaw);
    sounds_frame(s, dt);
}
