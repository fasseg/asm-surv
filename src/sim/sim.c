/* Creating a game, the order of a tick, events and the state hash. */
#include "sim/sim.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysinfo.h>

/* --- events --- */

sim_event *sim_emit(sim *s, event_kind kind, vec3 pos, u32 index, u16 id, float value) {
    /* When full the last one is replaced: events are for show, nothing depends on them */
    sim_event *const e = &s->events[s->event_count < MAX_EVENTS ? s->event_count++ : MAX_EVENTS - 1];
    *e = (sim_event){ .kind = (u16)kind, .id = id, .index = index, .pos = pos, .pos2 = pos, .value = value };
    return e;
}

void sim_message(sim *s, const char *fmt, ...) {
    sim_event *const e = sim_emit(s, EV_MESSAGE, s->player.body.pos, 0, 0, 0);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof e->text, fmt, ap);
    va_end(ap);
}

/* --- creation --- */

typedef struct row_job { terrain *t; u64 seed; int first, last; } row_job;
static void *row_worker(void *arg) {
    const row_job *const j = arg;
    terrain_rows(j->t, j->seed, j->first, j->last);
    return 0;
}

static void generate(terrain *t, u64 seed) {
    enum { MAX_WORKERS = 16 };
    const int n = clampi(get_nprocs(), 1, MAX_WORKERS);
    pthread_t threads[MAX_WORKERS];
    row_job jobs[MAX_WORKERS];
    int started[MAX_WORKERS] = { 0 };
    for (int i = 0; i < n; i++) {
        jobs[i] = (row_job){ t, seed, TERRAIN_N * i / n, TERRAIN_N * (i + 1) / n };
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
    for (int i = 0; i < w->prop_count; i++) add_model(s, BODY_PROP, (u32)i, w->props[i].model, w->props[i].pos, w->props[i].yaw, w->props[i].scale);
    for (int i = 0; i < w->loot_count; i++)
        if (w->loot[i].table < s->c->loot_count) add_model(s, BODY_LOOT, (u32)i, s->c->loot[w->loot[i].table].model, w->loot[i].pos, w->loot[i].yaw, 1);
    for (int i = 0; i < w->node_count; i++) node_add_body(s, (u32)i);
    for (int i = w->loot_count; i < s->container_top; i++) {
        container *const c = &s->containers[i];
        c->body = c->used && c->kind == 2 && c->owner == NONE32 ? phys_add(s->phys, BODY_LOOT, (u32)i, c->pos, 0, 1, &corpse_box, 1) : PHYS_NONE;
    }
    for (int i = 0; i < MAX_PIECES; i++) s->pieces[i].body = PHYS_NONE;
    for (int i = 0; i < MAX_CREATURES; i++) s->creatures[i].body_id = PHYS_NONE;
    s->player.body.ground_body = PHYS_NONE;
    s->structure_dirty = s->network_dirty = s->rooms_dirty = 1;
}

void sim_rebuild(sim *s) {
    phys_destroy(s->phys);
    s->phys = phys_create(s->ground);
    if (!s->phys) die("out of memory");
    add_bodies(s);
    s->event_count = 0;
    s->target = (sim_target){ .kind = BODY_NONE, .index = NONE32 };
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
    s->pieces[0] = (piece){ .def = (u16)def, .used = 1, .on = 1, .device = 0, .pos = pos, .yaw = at->yaw, .hp = s->c->pieces[def].hp, .stability = 1, .body = PHYS_NONE };
    s->piece_top = 1;
    device *const d = &s->devices[0];
    *d = (device){ .used = 1, .kind = DEVICE_CLIMATE_CORE, .container = NONE16, .power_net = NONE16, .water_net = NONE16, .target = NONE32, .timer = 1, .temperature = 15 };
    for (int i = 0; i < QUEUE_LEN; i++) {
        d->queue[i].recipe = NONE16;
        for (int k = 0; k < 6; k++) d->queue[i].inputs[k] = EMPTY_STACK;
    }
    s->device_top = 1;
}

/* A free spot near the middle of the start area */
static vec3 find_start(const sim *s) {
    vec3 at = s->layout->poi_count ? s->layout->pois[0].pos : v3(0, 0, 0);
    const vec3 middle = at;
    for (int i = 0; i < 200; i++) {
        const float r = 0.5f * sqrtf((float)i) * 1.5f, a = (float)i * 2.399963f;
        at = v3(middle.x + r * cosf(a), 0, middle.z + r * sinf(a));
        at.y = terrain_height(s->ground, at.x, at.z);
        u32 body[1];
        if (at.y > SEA_LEVEL + 0.5f && !phys_sphere(s->phys, v3_add(at, v3(0, 1, 0)), 1.2f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), body, 1)) return at;
    }
    at = middle;
    at.y = terrain_height(s->ground, at.x, at.z);
    return at;
}

static void start_player(sim *s) {
    player *const p = &s->player;
    const vec3 at = find_start(s);
    p->spawn = at;
    p->body = (capsule_state){ .pos = at, .ground_normal = { 0, 1, 0 }, .ground_body = PHYS_NONE };
    p->life = (survival){ .health = 100, .stamina = 100, .food = 80, .water = 80, .body_temp = 37 };
    p->bed_piece = NONE32;
    p->carry_max = 40;
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    for (int i = 0; i < WEAR_COUNT; i++) p->worn[i] = EMPTY_STACK;
    for (int i = 0; i < QUEUE_LEN; i++)
        for (int k = 0; k < 6; k++) p->craft[i].inputs[k] = EMPTY_STACK;
    /* All there is to begin with: something primitive that gives light */
    for (int i = 0; i < s->c->item_count; i++) {
        const item_def *const d = &s->c->items[i];
        if (d->era != ERA_STONE || d->stats.v[STAT_light] <= 0 || (d->kind != ITEM_TOOL && d->kind != ITEM_WEAPON)) continue;
        p->bag[0] = stack_make(s->c, i, 1, 50);
        break;
    }
}

sim *sim_create_on(const content *c, u64 seed, terrain *t) {
    sim *const s = calloc(1, sizeof *s);
    world_layout *const w = calloc(1, sizeof *w);
    if (!s || !w || !t) die("out of memory");
    s->c = c;
    s->seed = seed;
    s->ground = t;
    s->layout = w;
    world_populate(w, t, c);
    s->phys = phys_create(t);
    if (!s->phys) die("out of memory");
    s->rng = rng_seed(seed);
    s->time = day_fraction(0) > 0.2f ? 0 : 0.33 * DAY_SECONDS;
    weather_init(&s->weather, &s->rng);
    s->open_container = s->open_device = NONE32;

    for (int i = 0; i < MAX_PIECES; i++) s->pieces[i].def = s->pieces[i].device = NONE16;
    for (int i = 0; i < MAX_DROPS; i++) s->drops[i].stack = EMPTY_STACK;
    for (int i = 0; i < w->loot_count; i++) {
        container *const crate = &s->containers[i];
        *crate = (container){ .used = 1, .slots = 16, .kind = 1, .owner = (u32)i, .body = PHYS_NONE };
        for (int k = 0; k < CONTAINER_SLOTS; k++) crate->slot[k] = EMPTY_STACK;
    }
    s->container_top = w->loot_count;
    for (int i = 0; i < w->node_count; i++) s->nodes[i].hp = maxf(c->nodes[w->nodes[i].type].hp * w->nodes[i].scale, 0.1f);
    place_core(s);
    add_bodies(s);
    start_player(s);
    return s;
}

sim *sim_create(const content *c, u64 seed) {
    terrain *const t = malloc(sizeof *t);
    if (!t) die("out of memory");
    memset(t, 0, sizeof *t);
    generate(t, seed);
    return sim_create_on(c, seed, t);
}

void sim_destroy(sim *s) {
    if (!s) return;
    phys_destroy(s->phys);
    free(s->layout);
    free(s->ground);
    free(s);
}

/* --- tick --- */

static void command(sim *s, const sim_cmd *cmd) {
    if (s->player.life.dead) {
        if (cmd->kind == CMD_RESPAWN) player_respawn(s);
        return;
    }
    if (s->player.life.sleeping) { /* any deed wakes */
        s->player.life.sleeping = 0;
        if (cmd->kind == CMD_SLEEP) return;
    }
    switch (cmd->kind) {
    case CMD_MOVE_STACK: case CMD_DROP_STACK: case CMD_USE_ITEM: case CMD_SELECT_HOTBAR: case CMD_QUICK_MOVE: case CMD_SORT_BAG:
    case CMD_ATTACH_PART: case CMD_DETACH_PART: case CMD_REPAIR: case CMD_DISMANTLE: items_command(s, cmd); break;
    case CMD_CRAFT: case CMD_CRAFT_CANCEL: craft_command(s, cmd); break;
    case CMD_RESEARCH: research_command(s, cmd); break;
    case CMD_BUILD: case CMD_UPGRADE_PIECE: case CMD_REPAIR_PIECE: case CMD_REMOVE_PIECE: build_command(s, cmd); break;
    case CMD_TOGGLE_DEVICE: case CMD_LINK: case CMD_UNLINK: case CMD_SET_FILTER: network_command(s, cmd); break;
    case CMD_INTERACT: case CMD_USE_PIECE: case CMD_CLOSE: case CMD_SLEEP: player_command(s, cmd); break;
    case CMD_RELOAD: combat_command(s, cmd); break;
    default: break;
    }
}

void sim_tick(sim *s, const sim_input *in, const sim_cmd *cmds, int cmd_count) {
    s->event_count = 0;
    for (int i = 0; i < cmd_count; i++) command(s, &cmds[i]);

    const float dt = s->player.life.sleeping ? SIM_DT * SLEEP_RATE : SIM_DT;
    if (!s->cheats.no_weather) {
        const u8 before = s->weather.kind;
        weather_tick(&s->weather, &s->rng, s->time, dt);
        if (s->weather.kind != before) sim_emit(s, EV_WEATHER, s->player.body.pos, before, s->weather.kind, s->weather.intensity);
    }
    player_tick(s, in);
    survival_tick(s);
    craft_tick(s);
    network_tick(s);
    build_tick(s);
    rooms_tick(s);
    nodes_tick(s);
    creatures_tick(s);
    combat_tick(s, in);
    items_tick(s);
    s->time += (double)dt;
    s->tick++;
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
    h = hash_body(&p->body, h);
    MIX(p->yaw); MIX(p->pitch);
    MIX(l->health); MIX(l->stamina); MIX(l->food); MIX(l->water); MIX(l->body_temp); MIX(l->wetness); MIX(l->toxicity); MIX(l->radiation);
    MIX(l->bleeding); MIX(l->infection); MIX(l->fracture); MIX(l->dead); MIX(l->sleeping);
    h = hash_stacks(p->bag, BAG_SLOTS, h);
    h = hash_stacks(p->worn, WEAR_COUNT, h);
    MIX(p->hotbar); MIX(p->crouching); MIX(p->swing); MIX(p->reload); MIX(p->draw); MIX(p->recoil_pitch); MIX(p->recoil_yaw);
    MIX(p->skill); MIX(p->spawn); MIX(p->bed_piece); MIX(p->fall_speed);
    for (int i = 0; i < QUEUE_LEN && p->craft[i].count; i++) {
        MIX(p->craft[i].recipe); MIX(p->craft[i].count); MIX(p->craft[i].progress);
        h = hash_stacks(p->craft[i].inputs, 6, h);
    }
    return h;
}

static u64 hash_device(const device *d, u64 h) {
    MIX(d->kind); MIX(d->active); MIX(d->piece); MIX(d->container); MIX(d->filter); MIX(d->stored); MIX(d->water_stored); MIX(d->temperature);
    MIX(d->fuel); MIX(d->progress); MIX(d->timer); MIX(d->aim_yaw); MIX(d->aim_pitch);
    for (int i = 0; i < QUEUE_LEN && d->queue[i].count; i++) {
        MIX(d->queue[i].recipe); MIX(d->queue[i].count);
        h = hash_stacks(d->queue[i].inputs, 6, h);
    }
    return h;
}

/* Field by field: padding, body handles and values that are worked out again after loading stay out. */
u64 sim_hash(const sim *s) {
    u64 h = 0x5ee5;
    MIX(s->seed); MIX(s->tick); MIX(s->time); MIX(s->rng.state);
    static_assert(sizeof(weather) == 4 + 10 * sizeof(float), "weather has no padding");
    MIX(s->weather);
    h = hash_player(&s->player, h);
    MIX(s->known); MIX(s->studied); MIX(s->insight); MIX(s->climate_stage);
    MIX(s->raid_heat); MIX(s->raid_timer); MIX(s->raid_active);
    MIX(s->cheats); MIX(s->stats);
    for (int i = 0; i < s->piece_top; i++) {
        const piece *const p = &s->pieces[i];
        if (!p->used) continue;
        MIX(i); MIX(p->def); MIX(p->open); MIX(p->on); MIX(p->device); MIX(p->pos); MIX(p->yaw); MIX(p->hp);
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
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *const c = &s->creatures[i];
        if (!c->used) continue;
        MIX(i); MIX(c->mode); MIX(c->raid); MIX(c->def); MIX(c->group);
        h = hash_body(&c->body, h);
        MIX(c->yaw); MIX(c->target_yaw); MIX(c->hp); MIX(c->timer); MIX(c->attack_timer); MIX(c->stun); MIX(c->burn); MIX(c->goal); MIX(c->home); MIX(c->target_piece);
    }
    for (int i = 0; i < MAX_DROPS; i++) {
        const drop *const d = &s->drops[i];
        if (!d->used) continue;
        MIX(i); h = hash_stack(&d->stack, h);
        MIX(d->pos); MIX(d->vel); MIX(d->age);
    }
    for (int i = 0; i < MAX_PROJECTILES; i++) {
        const projectile *const p = &s->projectiles[i];
        if (!p->used) continue;
        MIX(i); MIX(p->from_player); MIX(p->damage_type); MIX(p->kind); MIX(p->pos); MIX(p->vel); MIX(p->damage); MIX(p->penetration);
        MIX(p->blast); MIX(p->life); MIX(p->gravity); MIX(p->item);
        h = hash_stack(&p->thrown, h);
    }
    return h;
}
