/* Creating a game, the order of a tick, events and the state hash. */
#include "sim/sim.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysinfo.h>
#include <time.h>

const char *const emote_names[EMOTE_COUNT] = { "wave", "point", "cheer", "clap", "shrug", "sit", "salute", "dance", "yes", "no", "talk" };
/* As long as their clips (assets clips) */
const float emote_seconds[EMOTE_COUNT] = { [EMOTE_WAVE] = 2.5f, [EMOTE_POINT] = 2, [EMOTE_CHEER] = 2.3f, [EMOTE_CLAP] = 2.5f, [EMOTE_SHRUG] = 1.8f, [EMOTE_SIT] = 0,
                                           [EMOTE_SALUTE] = 2, [EMOTE_DANCE] = 0, [EMOTE_YES] = 1.5f, [EMOTE_NO] = 1.9f, [EMOTE_TALK] = 0 };
/* Their clips are played in this time. A reload takes as long as it takes */
const float doing_seconds[DOING_COUNT] = { [DOING_PICKUP] = 0.9f, [DOING_EAT] = 2.6f, [DOING_DRINK] = 2.4f };

/* --- events --- */

sim_event *sim_emit(sim *s, event_kind kind, vec3 pos, u32 index, u16 id, float value) {
    /* When full the last one is replaced: events are for show, nothing depends on them */
    sim_event *const e = &s->events[s->event_count < MAX_EVENTS ? s->event_count++ : MAX_EVENTS - 1];
    *e = (sim_event){ .kind = (u16)kind, .id = id, .index = index, .pos = pos, .pos2 = pos, .value = value, .who = NOBODY, .to = TO_NEAR };
    return e;
}

sim_event *sim_emit_by(sim *s, u32 who, event_kind kind, vec3 pos, u32 index, u16 id, float value) {
    sim_event *const e = sim_emit(s, kind, pos, index, id, value);
    e->who = who < MAX_PLAYERS ? (u16)who : NOBODY;
    return e;
}

sim_event *sim_emit_to(sim *s, u32 who, event_kind kind, vec3 pos, u32 index, u16 id, float value) {
    sim_event *const e = sim_emit_by(s, who, kind, pos, index, id, value);
    e->to = e->who;                              /* nobody: lost, as it should be */
    return e;
}

void sim_message(sim *s, u32 who, const char *fmt, ...) {
    if (who >= MAX_PLAYERS) return;
    sim_event *const e = sim_emit_to(s, who, EV_MESSAGE, s->players[who].body.pos, 0, 0, 0);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof e->text, fmt, ap);
    va_end(ap);
}

void sim_message_at(sim *s, vec3 pos, const char *fmt, ...) {
    sim_event *const e = sim_emit(s, EV_MESSAGE, pos, 0, 0, 0);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof e->text, fmt, ap);
    va_end(ap);
}

int sim_event_for(const sim *s, const sim_event *e, u32 who) {
    if (!player_active(s, who)) return 0;
    if (!s->rules.online || e->to == TO_ALL) return 1;       /* alone in the world: all of it is yours */
    if (e->to != TO_NEAR) return e->to == who;
    return v3_dist(e->pos, s->players[who].body.pos) <= EVENT_RANGE;
}

/* Each player has room for REFUSALS_EACH a tick, so that nobody's flood hides what somebody else did */
void sim_refuse(sim *s, u32 who, cmd_kind cmd, refusal_reason why) {
    const u32 whose = who < MAX_PLAYERS ? who : MAX_PLAYERS;
    if (s->refusal_load[whose] >= REFUSALS_EACH || s->refusal_count >= MAX_REFUSALS) { s->refusals_lost++; return; }
    s->refusal_load[whose]++;
    s->refusals[s->refusal_count++] = (sim_refusal){ .tick = s->tick, .who = who < MAX_PLAYERS ? (u16)who : NOBODY, .cmd = (u8)(cmd < CMD_COUNT ? cmd : 0xff), .reason = (u8)why, .late = why >= REFUSE_FIRST_LATE };
}

/* --- players --- */

float sim_rate(const sim *s) { return !s->rules.online && s->players[0].used && s->players[0].life.sleeping ? SLEEP_RATE : 1; }

u32 player_nearest(const sim *s, vec3 pos, float range, float *dist) {
    u32 best = NONE32;
    for (u32 i = 0; i < (u32)s->player_top; i++) {
        const player *const p = &s->players[i];
        if (!p->used || !p->online || p->life.dead) continue;
        const float d = v3_dist(p->body.pos, pos);
        if (d <= range) { range = d; best = i; }
    }
    if (dist && best != NONE32) *dist = range;
    return best;
}

int player_near(const sim *s, vec3 pos, float range) {
    for (u32 i = 0; i < (u32)s->player_top; i++)
        if (player_active(s, i) && v3_dist(s->players[i].body.pos, pos) < range) return 1;
    return 0;
}

/* The state of the dice is all an onlooker would need to know every roll ahead. Fresh bits from outside make
 * whatever they worked out worthless. A recording has to keep the calls to play back the same game. */
void sim_stir(sim *s, u64 entropy) {
    s->rng.state ^= hash_bytes(&entropy, sizeof entropy, s->secret);
    (void)rng_u32(&s->rng);
}

/* --- creation --- */

typedef struct row_job { terrain *t; u64 seed; world_map map; int gen, first, last; } row_job;
static void *row_worker(void *arg) {
    const row_job *const j = arg;
    terrain_rows(j->t, j->seed, j->map, j->gen, j->first, j->last);
    return 0;
}

static void generate(terrain *t, u64 seed, world_map map, int gen) {
    enum { MAX_WORKERS = 16 };
    const int n = clampi(get_nprocs(), 1, MAX_WORKERS);
    pthread_t threads[MAX_WORKERS];
    row_job jobs[MAX_WORKERS];
    int started[MAX_WORKERS] = { 0 };
    for (int i = 0; i < n; i++) {
        jobs[i] = (row_job){ t, seed, map, gen, TERRAIN_N * i / n, TERRAIN_N * (i + 1) / n };
        if (i) started[i] = !pthread_create(&threads[i], 0, row_worker, &jobs[i]);
    }
    for (int i = 0; i < n; i++)
        if (!started[i]) row_worker(&jobs[i]);
    for (int i = 0; i < n; i++)
        if (started[i]) pthread_join(threads[i], 0);
    terrain_finish(t);
}

static void add_model(sim *s, body_kind kind, u32 owner, int model, vec3 pos, float yaw, float scale) {
    if (model >= s->c->model_count) return;
    const model_def *const m = &s->c->models[model];
    if (m->box_count) phys_add(s->phys, kind, owner, pos, yaw, scale, &s->c->boxes[m->box_first], m->box_count);
}

/* Fills an empty physics world from the state. Pieces and creatures get their bodies in their own modules. */
static void add_bodies(sim *s) {
    const world_layout *const w = s->layout;
    static const box corpse_box = { { 0, 0.2f, 0 }, { 0.45f, 0.2f, 0.3f } };
    int leaning = node_lean_boxes(s, 0, 0), next = 0;
    for (int i = 0; i < w->prop_count; i++) { const model_def *m = &s->c->models[w->props[i].model]; leaning += prop_boxes(&w->props[i], &s->c->boxes[m->box_first], m->box_count, 0, 0); }
    free(s->lean_boxes);
    s->lean_boxes = leaning ? malloc((size_t)leaning * sizeof(box)) : 0;
    if (leaning && !s->lean_boxes) die("out of memory");
    for (int i = 0; i < w->prop_count; i++) {
        const prop *p = &w->props[i]; const model_def *m = &s->c->models[p->model];
        const int n = prop_boxes(p, &s->c->boxes[m->box_first], m->box_count, s->lean_boxes + next, leaning - next);
        if (n) { phys_add(s->phys, BODY_PROP, (u32)i, p->pos, p->yaw, p->scale, s->lean_boxes + next, n); next += n; }
        else add_model(s, BODY_PROP, (u32)i, p->model, p->pos, p->yaw, p->scale);
    }
    for (int i = 0; i < w->loot_count; i++)
        if (w->loot[i].table < s->c->loot_count) add_model(s, BODY_LOOT, (u32)i, s->c->loot[w->loot[i].table].model, w->loot[i].pos, w->loot[i].yaw, 1);
    if (s->lean_boxes) node_lean_boxes(s, s->lean_boxes + next, next);
    for (int i = 0; i < w->node_count; i++) node_add_body(s, (u32)i);
    for (int i = w->loot_count; i < s->container_top; i++) {
        container *const c = &s->containers[i];
        c->body = c->used && c->kind == 2 && c->owner == NONE32 ? phys_add(s->phys, BODY_LOOT, (u32)i, c->pos, 0, 1, &corpse_box, 1) : PHYS_NONE;
    }
    for (int i = 0; i < MAX_PIECES; i++) s->pieces[i].body = PHYS_NONE;
    for (int i = 0; i < MAX_CREATURES; i++) s->creatures[i].body_id = PHYS_NONE;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        s->players[i].body.ground_body = PHYS_NONE;
        s->players[i].target = (sim_target){ .kind = BODY_NONE, .index = NONE32 };
    }
    s->structure_dirty = s->network_dirty = s->rooms_dirty = 1;
}

void sim_tops(sim *s) {
    s->creature_top = s->drop_top = s->projectile_top = s->base_top = 0;
    s->piece_free = s->device_free = s->container_free = s->drop_free = 0;
    near_changed(s);
    for (int i = 0; i < MAX_BASES; i++) if (s->bases[i].used) s->base_top = i + 1;
    for (int i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used) s->creature_top = i + 1;
    for (int i = 0; i < MAX_DROPS; i++) if (s->drops[i].used) s->drop_top = i + 1;
    for (int i = 0; i < MAX_PROJECTILES; i++) if (s->projectiles[i].used) s->projectile_top = i + 1;
}

void sim_rebuild(sim *s) {
    sim_tops(s);
    phys_destroy(s->phys);
    s->phys = phys_create(s->ground);
    if (!s->phys) die("out of memory");
    add_bodies(s);
    free(s->base_cells);                         /* the pieces may be others now */
    s->base_cells = 0;
    build_forget(s);
    rooms_forget(s);
    near_forget(s);
    stock_forget(s);
    stamps_all(s);
    people_recount(s);
    s->event_count = s->refusal_count = 0;
}

/* The one piece that the world itself owns: what the whole game is about repairing. */
static void place_core(sim *s) {
    if (s->layout->poi_count < 2) return;
    int def = 0;
    while (def < s->c->piece_count && s->c->pieces[def].device != DEVICE_CLIMATE_CORE) def++;
    if (def == s->c->piece_count) return;
    const poi *const at = &s->layout->pois[1];
    vec3 pos = at->pos;
    pos.y = terrain_height(s->ground, pos.x, pos.z);
    s->pieces[0] = (piece){ .def = (u16)def, .used = 1, .on = 1, .device = 0, .owner = NOBODY, .base = NONE16, .pos = pos, .yaw = at->yaw, .hp = s->c->pieces[def].hp, .stability = 1, .body = PHYS_NONE };
    s->piece_top = 1;
    device *const d = &s->devices[0];
    *d = (device){ .used = 1, .kind = DEVICE_CLIMATE_CORE, .container = NONE16, .power_net = NONE16, .water_net = NONE16, .target = NONE32, .timer = 1, .temperature = 15 };
    for (int i = 0; i < QUEUE_LEN; i++) {
        d->queue[i].recipe = NONE16;
        for (int k = 0; k < 6; k++) d->queue[i].inputs[k] = EMPTY_STACK;
    }
    s->device_top = 1;
}

/* A free spot near the middle of the start area, clear of everybody who is already there */
vec3 player_shore(const sim *s, u32 who) {
    vec3 at = s->layout->poi_count ? s->layout->pois[0].pos : v3(0, 0, 0);
    const vec3 middle = at;
    const int tries = s->player_top > 1 ? 1500 : 200;        /* a crowd needs more room */
    for (int i = 0; i < tries; i++) {
        const float r = 0.5f * sqrtf((float)i) * 1.5f, a = (float)i * 2.399963f;
        at = v3(middle.x + r * cosf(a), 0, middle.z + r * sinf(a));
        at.y = terrain_height(s->ground, at.x, at.z);
        u32 body[1];
        if (at.y <= SEA_LEVEL + 0.5f || phys_sphere(s->phys, v3_add(at, v3(0, 1, 0)), 1.2f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), body, 1)) continue;
        int taken = 0;
        for (u32 k = 0; k < (u32)s->player_top && !taken; k++) taken = k != who && player_active(s, k) && v3_dist(s->players[k].body.pos, at) < 2;
        if (!taken) return at;
    }
    at = middle;
    at.y = terrain_height(s->ground, at.x, at.z);
    return at;
}

/* A newcomer: empty-handed but for a light, knowing nothing */
void player_start(sim *s, u32 who) {
    player *const p = &s->players[who];
    memset(p, 0, sizeof *p);
    p->used = p->online = 1;
    s->player_top = maxi(s->player_top, (int)who + 1);
    const vec3 at = player_shore(s, who);
    p->spawn = at;
    p->body = (capsule_state){ .pos = at, .ground_normal = { 0, 1, 0 }, .ground_body = PHYS_NONE };
    p->life = (survival){ .health = 100, .stamina = 100, .food = 80, .water = 80, .body_temp = 37 };
    p->bed_piece = p->open_container = p->open_device = NONE32;
    p->target = (sim_target){ .kind = BODY_NONE, .index = NONE32 };
    p->carry_max = content_carry(s->c);
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    for (int i = 0; i < WEAR_COUNT; i++) p->worn[i] = EMPTY_STACK;
    for (int i = 0; i < QUEUE_LEN; i++)
        for (int k = 0; k < 6; k++) p->craft[i].inputs[k] = EMPTY_STACK;
    p->hotbar = HOTBAR - 1;                      /* hands empty: the last place fills up last */
    /* All there is to begin with: something primitive that gives light */
    for (int i = 0; i < s->c->item_count; i++) {
        const item_def *const d = &s->c->items[i];
        if (d->era != ERA_STONE || d->stats.v[STAT_light] <= 0 || (d->kind != ITEM_TOOL && d->kind != ITEM_WEAPON)) continue;
        p->bag[0] = stack_make(s->c, i, 1, 50);
        break;
    }
    /* And what the content says a newcomer has: water and a bite for the first day */
    for (int i = 0; i < s->c->item_count; i++) {
        item_stack kit = stack_make(s->c, i, s->c->items[i].start, 50);
        if (!stack_empty(&kit)) slots_add(s->c, p->bag, BAG_SLOTS, &kit);
    }
}

void sim_go_online(sim *s) {
    if (s->rules.online) return;
    s->rules.online = 1;
    for (int i = 0; i < s->player_top; i++) { s->players[i].life.sleeping = 0; s->players[i].since = s->tick; person_look(&s->players[i]); }   /* no more skipping the night */
    bases_rebuild(s);
    people_recount(s);
}

sim *sim_create_on(const content *c, u64 seed, terrain *t) {
    sim *const s = calloc(1, sizeof *s);
    world_layout *const w = calloc(1, sizeof *w);
    if (!s || !w || !t) die("out of memory");
    s->c = c;
    s->seed = seed;
    s->ground = t;
    s->gen = t->gen;
    s->layout = w;
    world_populate(w, t, c);
    s->phys = phys_create(t);
    if (!s->phys) die("out of memory");
    s->secret = seed;                            /* a server replaces it before anything is rolled: sim_set_secret */
    s->rng = rng_seed(s->secret);
    s->time = day_fraction(0) > 0.2f ? 0 : 0.33 * DAY_SECONDS;
    weather_begin(&s->weather, &s->rng, (world_map)t->map);

    for (int i = 0; i < MAX_PIECES; i++) s->pieces[i].def = s->pieces[i].device = s->pieces[i].owner = s->pieces[i].base = NONE16;
    for (int i = 0; i < MAX_CREATURES; i++) s->creatures[i].target = s->creatures[i].base = NOBODY;
    s->bases[0] = (base_state){ .used = 1, .who = NOBODY };        /* single player: all that gets built is one base */
    s->base_top = 1;
    for (int i = 0; i < MAX_DROPS; i++) s->drops[i].stack = EMPTY_STACK;
    for (int i = 0; i < w->loot_count; i++) {
        container *const crate = &s->containers[i];
        *crate = (container){ .used = 1, .slots = 16, .kind = 1, .owner = (u32)i, .body = PHYS_NONE };
        for (int k = 0; k < CONTAINER_SLOTS; k++) crate->slot[k] = EMPTY_STACK;
    }
    s->container_top = w->loot_count;
    for (int i = 0; i < w->node_count; i++) s->nodes[i].hp = maxf(c->nodes[w->nodes[i].type].hp * w->nodes[i].scale, 0.1f);
    s->nodes_known = w->node_count;
    place_core(s);
    add_bodies(s);
    player_start(s, 0);
    people_first(s);
    return s;
}

sim *sim_create(const content *c, u64 seed, world_map map, int gen) {
    terrain *const t = malloc(sizeof *t);
    if (!t) die("out of memory");
    memset(t, 0, sizeof *t);
    generate(t, seed, map, gen);
    return sim_create_on(c, seed, t);
}

void sim_destroy(sim *s) {
    if (!s) return;
    phys_destroy(s->phys);
    free(s->lean_boxes);
    free(s->node_leans);
    free(s->base_cells);
    build_forget(s);
    rooms_forget(s);
    near_forget(s);
    stock_forget(s);
    free(s->stock_told);
    stamps_forget(s);
    free(s->layout);
    free(s->ground);
    free(s);
}

void sim_set_secret(sim *s, u64 secret) {
    s->secret = secret;
    s->rng = rng_seed(secret);
    weather_begin(&s->weather, &s->rng, (world_map)s->ground->map);
}

/* --- tick --- */

static void command(sim *s, const sim_cmd *sent) {
    sim_cmd cmd = *sent;
    const u32 who = cmd.who;
    if (!player_active(s, who) || s->players[who].leaving) { sim_refuse(s, who, cmd.kind, REFUSE_INDEX); return; }   /* nobody speaks for a body left behind */
    if (!cmd.trusted) {
        const int looks = sim_cmd_looks(&cmd);
        const refusal_reason why = s->cmd_load[who] >= MAX_CMDS_TICK || (looks && s->sight_load[who] >= MAX_SIGHT_TICK) ? REFUSE_FLOOD : sim_cmd_check(s, &cmd);
        s->cmd_load[who] += s->cmd_load[who] < 255;
        s->sight_load[who] += looks && s->sight_load[who] < 255;
        if (why) {
            sim_refuse(s, who, cmd.kind, why);
            /* An honest player gets these now and then and should know why nothing happened */
            if (why == REFUSE_REACH) sim_message(s, who, "Too far away");
            else if (why == REFUSE_SIGHT) sim_message(s, who, "You can't see that from here");
            else if (why == REFUSE_NOT_YOURS || (why == REFUSE_LOCKED && sim_cmd_changes(&cmd))) sim_message(s, who, "This is not yours");
            else if (why == REFUSE_LOCKED) sim_message(s, who, "Locked");
            return;
        }
    }
    player *const p = &s->players[who];
    if (p->life.dead) {
        if (cmd.kind == CMD_RESPAWN) player_respawn(s, who);
        return;
    }
    if (p->life.sleeping) { /* any deed wakes */
        p->life.sleeping = 0;
        player_rise(s, who);
        if (cmd.kind == CMD_SLEEP) return;
    }
    player_deed(s, who, cmd.kind);
    switch (cmd.kind) {
    case CMD_MOVE_STACK: case CMD_DROP_STACK: case CMD_USE_ITEM: case CMD_SELECT_HOTBAR: case CMD_QUICK_MOVE: case CMD_SORT_BAG:
    case CMD_ATTACH_PART: case CMD_DETACH_PART: case CMD_REPAIR: case CMD_DISMANTLE: items_command(s, who, &cmd); break;
    case CMD_CRAFT: case CMD_CRAFT_CANCEL: craft_command(s, who, &cmd); break;
    case CMD_RESEARCH: research_command(s, who, &cmd); break;
    case CMD_BUILD: case CMD_UPGRADE_PIECE: case CMD_REPAIR_PIECE: case CMD_REMOVE_PIECE: build_command(s, who, &cmd); break;
    case CMD_TOGGLE_DEVICE: case CMD_LINK: case CMD_UNLINK: case CMD_SET_FILTER: network_command(s, who, &cmd); break;
    case CMD_INTERACT: case CMD_USE_PIECE: case CMD_CLOSE: case CMD_SLEEP: case CMD_EMOTE: player_command(s, who, &cmd); break;
    case CMD_RELOAD: combat_command(s, who, &cmd); break;
    case CMD_LOCK: case CMD_CREW: case CMD_UNSTUCK: people_command(s, who, &cmd); break;
    default: break;
    }
}

u64 *sim_lap;
static u64 lap_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000000u + (u64)t.tv_nsec; }
#define LAP(part) do { if (sim_lap) { const u64 now_ = lap_now(); sim_lap[part] += now_ - lap; lap = now_; } } while (0)

void sim_tick(sim *s, const sim_input *inputs, int input_count, const sim_cmd *cmds, int cmd_count) {
    u64 lap = sim_lap ? lap_now() : 0;
    s->event_count = s->refusal_count = 0;
    memset(s->cmd_load, 0, sizeof s->cmd_load);
    memset(s->sight_load, 0, sizeof s->sight_load);
    memset(s->refusal_load, 0, sizeof s->refusal_load);
    /* One after the other, in the order given: two hands in one chest never hold the same stack */
    for (int i = 0; i < cmd_count; i++) command(s, &cmds[i]);

    const float dt = SIM_DT * sim_rate(s);
    if (!s->cheats.no_weather) {
        const u8 before = s->weather.kind;
        weather_tick(&s->weather, &s->rng, s->time, dt);
        if (s->weather.kind != before) sim_emit(s, EV_WEATHER, v3(0, 0, 0), before, s->weather.kind, s->weather.intensity)->to = TO_ALL;
    }
    LAP(PART_COMMANDS);
    sim_input held[MAX_PLAYERS];
    const u32 top = (u32)s->player_top;
    for (u32 who = 0; who < top; who++) {
        if (!player_active(s, who) || s->hold[who]) continue;
        /* Nothing sent: stands still and keeps looking where it looked */
        const sim_input idle = { .yaw = s->players[who].yaw, .pitch = s->players[who].pitch };
        held[who] = (int)who < input_count && inputs && !s->players[who].leaving ? inputs[who] : idle;
        int bad = 0;                             /* a look that is no number leaves the head where it was */
        if (!isfinite(held[who].yaw)) { held[who].yaw = idle.yaw; bad = 1; }
        if (!isfinite(held[who].pitch)) { held[who].pitch = idle.pitch; bad = 1; }
        if (sim_input_clean(&held[who]) || bad) sim_refuse(s, who, CMD_NONE, REFUSE_VALUE);
        player_tick(s, who, &held[who]);
    }
    LAP(PART_PLAYERS);
    survival_tick(s); LAP(PART_SURVIVAL);
    craft_tick(s); LAP(PART_CRAFT);
    network_tick(s); LAP(PART_NETWORK);
    build_tick(s); LAP(PART_BUILD);
    rooms_tick(s); LAP(PART_ROOMS);
    nodes_tick(s); LAP(PART_NODES);
    creatures_tick(s); near_changed(s); LAP(PART_CREATURES);     /* they have moved */
    combat_tick(s);
    for (u32 who = 0; who < top; who++) if (player_active(s, who) && !s->hold[who]) weapon_tick(s, who, &held[who]);
    LAP(PART_COMBAT);
    items_tick(s);
    people_tick(s); LAP(PART_ITEMS);
    s->time += (double)dt;
    s->tick++;
    stamps_tick(s); LAP(PART_STAMPS);
}

void sim_copy_state(const sim *s, sim *into) {
    /* Devices and containers are four fifths of the state. Their slots above the highest used one are read by nobody who
     * saves or hashes, and stay in the copy as they were. */
    static_assert(offsetof(sim, devices) < offsetof(sim, containers), "the order the copy goes in");
    const size_t devices = offsetof(sim, devices) + sizeof(device) * (size_t)s->device_top, after_devices = offsetof(sim, devices) + sizeof s->devices;
    const size_t containers = offsetof(sim, containers) + sizeof(container) * (size_t)s->container_top, after_containers = offsetof(sim, containers) + sizeof s->containers;
    const char *from = (const char *)s;
    char *to = (char *)into;
    memcpy(to, from, devices);
    memcpy(to + after_devices, from + after_devices, containers - after_devices);
    /* ... and the records of everybody who was ever here are the last thing in it. Nothing is asked of `into`: what
     * lies above people_top there is read by nobody either */
    memcpy(to + after_containers, from + after_containers, offsetof(sim, people) + sizeof(person) * (size_t)s->people_top - after_containers);
    into->phys = 0; into->ground = 0; into->base_cells = 0; into->lean_boxes = 0; into->node_leans = 0;
    into->build_work = 0; into->rooms_work = 0; into->near_work = 0; into->stock_work = 0; into->stock_told = 0; into->stamps = 0;
}

/* --- hash --- */

#define MIX(field) h = hash_bytes(&(field), sizeof(field), h)

static u64 hash_stack(const item_stack *st, u64 h) {
    static_assert(sizeof(item_stack) == 12 + 4 * STACK_PARTS, "item_stack has no padding");
    return stack_empty(st) ? h * 31 + 7 : hash_bytes(st, sizeof *st, h);
}

static u64 hash_stacks(const item_stack *st, int n, u64 h) {
    for (int i = 0; i < n; i++) h = hash_stack(&st[i], h);
    return h;
}

static u64 hash_body(const capsule_state *b, u64 h) {
    MIX(b->pos); MIX(b->vel); MIX(b->grounded);
    return h;
}

static u64 hash_player(const player *p, u64 h) {
    const survival *const l = &p->life;
    MIX(p->online); MIX(p->id);
    h = hash_body(&p->body, h);
    MIX(p->yaw); MIX(p->pitch);
    MIX(l->health); MIX(l->stamina); MIX(l->food); MIX(l->water); MIX(l->body_temp); MIX(l->wetness); MIX(l->toxicity); MIX(l->radiation);
    MIX(l->bleeding); MIX(l->infection); MIX(l->fracture); MIX(l->dead); MIX(l->sleeping);
    h = hash_stacks(p->bag, BAG_SLOTS, h);
    h = hash_stacks(p->worn, WEAR_COUNT, h);
    MIX(p->hotbar); MIX(p->crouching); MIX(p->swing); MIX(p->reload); MIX(p->draw); MIX(p->recoil_pitch); MIX(p->recoil_yaw);
    MIX(p->skill); MIX(p->spawn); MIX(p->bed_piece); MIX(p->fall_speed);
    if (p->caves_seen) MIX(p->caves_seen);              /* none: the digest every older game had */
    for (int i = 0; i < QUEUE_LEN && p->craft[i].count; i++) {
        MIX(p->craft[i].recipe); MIX(p->craft[i].count); MIX(p->craft[i].progress);
        h = hash_stacks(p->craft[i].inputs, 6, h);
    }
    MIX(p->known); MIX(p->studied); MIX(p->insight); MIX(p->cheats); MIX(p->stats);
    MIX(p->look); MIX(p->doing); MIX(p->doing_arg); MIX(p->hits); MIX(p->hit_from); MIX(p->doing_since); MIX(p->doing_until);
    MIX(p->seat); MIX(p->seat_yaw); MIX(p->stood); MIX(p->seat_pause);
    return h;
}

static u64 hash_device(const device *d, u64 h) {
    MIX(d->kind); MIX(d->active); MIX(d->piece); MIX(d->container); MIX(d->filter); MIX(d->stored); MIX(d->water_stored); MIX(d->temperature);
    MIX(d->fuel); MIX(d->progress); MIX(d->timer); MIX(d->aim_yaw); MIX(d->aim_pitch);
    for (int i = 0; i < QUEUE_LEN && d->queue[i].count; i++) {
        MIX(d->queue[i].recipe); MIX(d->queue[i].count); MIX(d->queue[i].who);
        h = hash_stacks(d->queue[i].inputs, 6, h);
    }
    return h;
}

/* What came with the crews. A game alone has none of it, and its hash is what it always was. */
static u64 hash_people(const sim *s, u64 h) {
    MIX(s->rules.decay);
    for (int i = 0; i < s->player_top; i++) {
        const player *const p = &s->players[i];
        if (p->used) { MIX(p->person); MIX(p->leaving); MIX(p->vanish_at); MIX(p->fight_until); MIX(p->since); MIX(p->unstuck_at); MIX(p->unstuck_pos); MIX(p->unstuck_health); }
    }
    for (int i = 0; i < s->base_top; i++) if (s->bases[i].used) { MIX(s->bases[i].holder); MIX(s->bases[i].changed); }
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used) MIX(s->pieces[i].lock);
    for (int i = 0; i < s->device_top; i++) if (s->devices[i].used) { MIX(s->devices[i].user); MIX(s->devices[i].held); }
    for (int i = 0; i < s->drop_top; i++) if (s->drops[i].used) MIX(s->drops[i].from);
    for (int i = 0; i < 5; i++) { MIX(s->climate_by[i].person); MIX(s->climate_by[i].name); MIX(s->climate_by[i].tick); }
    for (int i = 0; i < MAX_CREWS; i++) {
        const crew *const c = &s->crews[i];
        if (!c->used) continue;
        MIX(i); MIX(c->count); MIX(c->founder); MIX(c->name); MIX(c->changed); MIX(c->since);
        h = hash_bytes(c->member, sizeof c->member[0] * c->count, h);
    }
    for (int i = 0; i < s->people_top; i++) {
        const person *const q = &s->people[i];
        if (!q->used) continue;
        MIX(i); MIX(q->gone); MIX(q->slot); MIX(q->name); MIX(q->crew); MIX(q->invite); MIX(q->grace_crew); MIX(q->grace_person); MIX(q->rights);
        MIX(q->seen); MIX(q->played); MIX(q->joined); MIX(q->invited); MIX(q->grace_until); MIX(q->unstuck);
        if (q->slot >= MAX_PLAYERS) h = hash_player(&q->saved, h);
    }
    return h;
}

/* Field by field: padding, body handles and values that are worked out again after loading stay out. */
u64 sim_hash(const sim *s) {
    u64 h = 0x5ee5;
    MIX(s->seed); MIX(s->secret); MIX(s->tick); MIX(s->time); MIX(s->rng.state);
    static_assert(sizeof(weather) == 4 + 10 * sizeof(float), "weather has no padding");
    MIX(s->weather);
    MIX(s->rules.online); MIX(s->rules.pvp); MIX(s->rules.raze);
    MIX(s->cheats.no_ai); MIX(s->cheats.no_weather); MIX(s->climate_stage);
    for (int i = 0; i < s->player_top; i++)
        if (s->players[i].used) { MIX(i); h = hash_player(&s->players[i], h); }
    for (int i = 0; i < MAX_BASES; i++) {
        const base_state *const b = &s->bases[i];
        if (b->used) { MIX(i); MIX(b->raid); MIX(b->who); MIX(b->heat); MIX(b->timer); }
    }
    for (int i = 0; i < s->piece_top; i++) {
        const piece *const p = &s->pieces[i];
        if (!p->used) continue;
        MIX(i); MIX(p->def); MIX(p->open); MIX(p->on); MIX(p->device); MIX(p->owner); MIX(p->base); MIX(p->pos); MIX(p->yaw); MIX(p->hp);
    }
    for (int i = 0; i < s->device_top; i++)
        if (s->devices[i].used) { MIX(i); h = hash_device(&s->devices[i], h); }
    for (int i = 0; i < s->link_top; i++) {
        const link *const l = &s->links[i];
        if (l->used) { MIX(i); MIX(l->kind); MIX(l->a); MIX(l->b); }
    }
    for (int i = 0; i < s->container_top; i++) {
        const container *const c = &s->containers[i];
        if (!c->used) continue;
        MIX(i); MIX(c->slots); MIX(c->looted); MIX(c->kind); MIX(c->owner);
        if (c->kind == 2) MIX(c->pos);
        h = hash_stacks(c->slot, mini(c->slots, CONTAINER_SLOTS), h);
    }
    for (int i = 0; i < s->layout->node_count; i++) { MIX(s->nodes[i].hp); MIX(s->nodes[i].respawn); MIX(s->nodes[i].gone); }
    for (int i = 0; i < s->creature_top; i++) {
        const creature *const c = &s->creatures[i];
        if (!c->used) continue;
        MIX(i); MIX(c->mode); MIX(c->raid); MIX(c->def); MIX(c->group); MIX(c->target); MIX(c->base);
        h = hash_body(&c->body, h);
        MIX(c->yaw); MIX(c->target_yaw); MIX(c->hp); MIX(c->timer); MIX(c->attack_timer); MIX(c->stun); MIX(c->burn); MIX(c->goal); MIX(c->home); MIX(c->target_piece);
    }
    for (int i = 0; i < s->drop_top; i++) {
        const drop *const d = &s->drops[i];
        if (!d->used) continue;
        MIX(i); h = hash_stack(&d->stack, h);
        MIX(d->pos); MIX(d->vel); MIX(d->age);
    }
    for (int i = 0; i < s->projectile_top; i++) {
        const projectile *const p = &s->projectiles[i];
        if (!p->used) continue;
        MIX(i); MIX(p->from_player); MIX(p->owner); MIX(p->damage_type); MIX(p->kind); MIX(p->pos); MIX(p->vel); MIX(p->damage); MIX(p->penetration);
        MIX(p->blast); MIX(p->life); MIX(p->gravity); MIX(p->item);
        h = hash_stack(&p->thrown, h);
    }
    return s->rules.online ? hash_people(s, h) : h;
}
