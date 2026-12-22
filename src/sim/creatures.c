/* Creature spawning, senses, minds, navigation, corpses and raids.
 * Every decision follows from saved state, so there are no caches here: a creature re-plans from where it stands. */
#include "sim/sim.h"

enum { MAX_LIVE = 72, MAX_AMBIENT = 34, MAX_CORPSES = 32, THINK_TICKS = 12, STEER_TICKS = 4, SPAWN_TICKS = 120, HEAT_TICKS = 600 };
enum { ANIM_IDLE, ANIM_WALK, ANIM_RUN, ANIM_ATTACK, ANIM_HIT, ANIM_DIE };
/* sim.raid_active: 0 none, 1 warning, n >= 2 means wave n-1 is on the field. While it is set, raid_heat holds the raid's strength. */
enum { RAID_NONE, RAID_WARNING, RAID_FIRST_WAVE };

#define GRAVITY 9.81f
#define DEG (PI_F / 180)
#define SPAWN_MIN 40.0f
#define SPAWN_MAX 140.0f
#define DESPAWN 210.0f
#define STEP_HEIGHT 0.55f
#define CORPSE_TIME 300.0f
#define RAID_LIMIT 420.0f           /* seconds until raiders give up */
#define RAID_WAVE_GAP 75.0f
#define RAID_HEAT_FULL 100.0f
#define RAID_FIRST_DAY 2
#define OBSTACLES (BODY_SOLID & ~BODY_BIT(BODY_TERRAIN))

/* Things computed once per tick */
typedef struct tick_ctx { float light, water, haze; int paths, picks; } tick_ctx;
typedef struct senses { float dist; int sees, hears; vec3 player; } senses;

static const creature_def *cdef(const sim *s, const creature *c) { return &s->c->creatures[c->def]; }
static int alive(const creature *c) { return c->used && c->mode != CM_DEAD; }
static int ranged(const creature_def *d) { return d->attack == ATTACK_BOW || d->attack == ATTACK_GUN || d->attack == ATTACK_BEAM || d->attack == ATTACK_THROW; }
static int harmless(const creature_def *d) { return d->attack == ATTACK_NONE || d->damage <= 0; }
/* The weaker drones look for prey, the strongest ones are what they call. */
static int is_scout(const sim *s, const creature_def *d) {
    if (d->mind != MIND_DRONE) return 0;
    for (int i = 0; i < s->c->creature_count; i++)
        if (s->c->creatures[i].mind == MIND_DRONE && s->c->creatures[i].damage > d->damage) return 1;
    return 0;
}
static float flat_dist(vec3 a, vec3 b) { const float x = a.x - b.x, z = a.z - b.z; return sqrtf(x * x + z * z); }
static float yaw_to(vec3 from, vec3 to) { return atan2f(from.x - to.x, from.z - to.z); }
static vec3 ground_at(const sim *s, float x, float z) { return v3(x, terrain_height(s->ground, x, z), z); }
static vec3 player_chest(const sim *s) { return v3_add(s->player.body.pos, v3(0, s->player.crouching ? 0.7f : 1.2f, 0)); }
static vec3 creature_eye(const creature *c, const creature_def *d) { return v3_add(c->body.pos, v3(0, d->height * 0.85f, 0)); }

static int line_clear(const sim *s, vec3 a, vec3 b, u32 kinds) {
    const vec3 d = v3_sub(b, a);
    const float l = v3_len(d);
    ray_hit h;
    return l < 0.05f || !phys_raycast(s->phys, a, v3_mul(d, 1 / l), l, kinds, PHYS_NONE, &h);
}

static void set_mode(creature *c, creature_mode mode, float timer) { c->mode = (u8)mode; c->timer = timer; }

static void set_anim(creature *c, int anim) {
    if (c->anim == anim) return;
    c->anim = (u8)anim;
    c->anim_time = 0;
}

/* --- bodies --- */

/* Unit-high boxes of growing width. The body's scale is the creature's height, so no box needs to be made at run time. */
#define B(r) { { 0, 0.5f, 0 }, { r, 0.5f, r } }
static const box body_boxes[] = { B(0.1f), B(0.15f), B(0.2f), B(0.25f), B(0.3f), B(0.4f), B(0.5f), B(0.6f), B(0.8f), B(1.0f), B(1.5f), B(2.0f) };
#undef B

/* body_id is not saved, so after loading it may name anything. */
static void body_sync(sim *s, u32 i) {
    creature *c = &s->creatures[i];
    const phys_body *b = c->body_id < PHYS_MAX_BODIES ? phys_get(s->phys, c->body_id) : 0;
    if (b && b->kind == BODY_CREATURE && b->owner == i) { phys_move(s->phys, c->body_id, c->body.pos, c->yaw); return; }
    const creature_def *d = cdef(s, c);
    const float ratio = d->radius / maxf(d->height, 0.1f);
    size_t k = 0;
    while (k + 1 < COUNT(body_boxes) && body_boxes[k].half.x < ratio * 0.95f) k++;
    c->body_id = phys_add(s->phys, BODY_CREATURE, i, c->body.pos, c->yaw, d->height, &body_boxes[k], 1);
}

static void body_remove(sim *s, u32 i) {
    creature *c = &s->creatures[i];
    const phys_body *b = c->body_id < PHYS_MAX_BODIES ? phys_get(s->phys, c->body_id) : 0;
    if (b && b->kind == BODY_CREATURE && b->owner == i) phys_remove(s->phys, c->body_id);
    c->body_id = PHYS_NONE;
}

static void creature_free(sim *s, u32 i) {
    body_remove(s, i);
    memset(&s->creatures[i], 0, sizeof s->creatures[i]);
    s->creatures[i].body_id = PHYS_NONE;
    s->creatures[i].target_piece = NONE32;
}

/* --- corpses --- */

static int corpse_container(const sim *s, u32 creature_index) {
    for (int i = s->layout ? s->layout->loot_count : 0; i < s->container_top; i++)
        if (s->containers[i].used && s->containers[i].kind == 2 && s->containers[i].owner == creature_index) return i;
    return -1;
}

static int corpse_body_ok(const sim *s, int k) {
    const phys_body *b = s->containers[k].body < PHYS_MAX_BODIES ? phys_get(s->phys, s->containers[k].body) : 0;
    return b && b->kind == BODY_LOOT && b->owner == (u32)k;
}

/* A low box to look at and open. */
static void corpse_body(sim *s, u32 i, int k) {
    container *box_ = &s->containers[k];
    const creature *c = &s->creatures[i];
    box_->pos = c->body.pos;
    if (corpse_body_ok(s, k)) { phys_move(s->phys, box_->body, box_->pos, c->yaw); return; }
    static const box flat = { { 0, 0.25f, 0 }, { 0.5f, 0.25f, 0.5f } };
    box_->body = phys_add(s->phys, BODY_LOOT, (u32)k, box_->pos, c->yaw, clampf(cdef(s, c)->radius * 1.6f, 0.6f, 1.8f), &flat, 1);
}

static void corpse_remove(sim *s, u32 i) {
    const int k = corpse_container(s, i);
    if (k >= 0) {
        if (s->open_container == (u32)k) s->open_container = NONE32;
        if (corpse_body_ok(s, k)) phys_remove(s->phys, s->containers[k].body);
        memset(&s->containers[k], 0, sizeof s->containers[k]);
        s->containers[k].body = PHYS_NONE;
    }
    creature_free(s, i);
}

static void corpse_loot(sim *s, u32 i) {
    const creature *c = &s->creatures[i];
    const u16 table = cdef(s, c)->loot;
    if (table >= s->c->loot_count) return;
    const loot_def *l = &s->c->loot[table];
    float total = 0;
    for (int e = 0; e < l->entry_count; e++) total += l->entries[e].weight;
    const int rolls = l->rolls_min + (int)rng_below(&s->rng, (u32)maxi(l->rolls_max - l->rolls_min, 0) + 1);
    if (total <= 0 || rolls <= 0) return;

    int k = s->layout ? s->layout->loot_count : 0;
    while (k < MAX_CONTAINERS && s->containers[k].used) k++;
    container *box_ = k < MAX_CONTAINERS ? &s->containers[k] : 0;
    if (box_) {
        *box_ = (container){ .used = 1, .slots = 12, .kind = 2, .owner = i, .pos = c->body.pos, .body = PHYS_NONE };
        for (int j = 0; j < CONTAINER_SLOTS; j++) box_->slot[j] = EMPTY_STACK;
        s->container_top = maxi(s->container_top, k + 1);
    }
    for (int r = 0; r < rolls; r++) {
        float pick = rng_f(&s->rng) * total;
        int e = 0;
        while (e + 1 < l->entry_count && (pick -= l->entries[e].weight) >= 0) e++;
        const loot_entry *entry = &l->entries[e];
        const int count = entry->min + (int)rng_below(&s->rng, (u32)maxi(entry->max - entry->min, 0) + 1);
        if (entry->item >= s->c->item_count || count <= 0) continue;
        item_stack st = stack_make(s->c, entry->item, count, 25 + (int)rng_below(&s->rng, 45));
        if (box_) slots_add(s->c, box_->slot, box_->slots, &st);
        if (!stack_empty(&st)) drop_spawn(s, st, v3_add(c->body.pos, v3(0, 0.5f, 0)), v3(0, 1, 0));
    }
}

static void creature_die(sim *s, u32 i, int by_player) {
    creature *c = &s->creatures[i];
    set_mode(c, CM_DEAD, CORPSE_TIME);
    set_anim(c, ANIM_DIE);
    c->hp = c->burn = c->stun = 0;
    c->body.vel = v3(0, c->body.vel.y, 0);
    if (by_player) { s->stats.kills++; skill_gain(s, SKILL_COMBAT, 0.4f + cdef(s, c)->hp * 0.005f); }
    sim_emit(s, EV_CREATURE_DIED, c->body.pos, i, c->def, (float)by_player);
    body_remove(s, i);
    corpse_loot(s, i);
}

static void corpse_tick(sim *s, u32 i) {
    creature *c = &s->creatures[i];
    c->timer -= SIM_DT;
    c->anim_time += SIM_DT;
    if (!c->body.grounded && c->anim_time < 10) {
        c->body.vel.y -= GRAVITY * SIM_DT;
        phys_capsule_move(s->phys, &c->body, cdef(s, c)->radius, cdef(s, c)->height, 0, SIM_DT, BODY_SOLID, PHYS_NONE);
    }
    if (c->anim_time > 0.5f && (s->tick + i) % 60) return;
    const int k = corpse_container(s, i);
    if (k >= 0) corpse_body(s, i, k);
    int empty = 1;
    if (k >= 0) for (int j = 0; j < s->containers[k].slots; j++) empty &= stack_empty(&s->containers[k].slot[j]);
    if (c->timer <= 0 || (empty && c->timer < CORPSE_TIME - 20 && (k < 0 || s->open_container != (u32)k))) corpse_remove(s, i);
}

/* --- spawning --- */

static void count_creatures(const sim *s, int *live, int *dead) {
    *live = *dead = 0;
    for (int i = 0; i < MAX_CREATURES; i++) {
        if (!s->creatures[i].used) continue;
        if (s->creatures[i].mode == CM_DEAD) ++*dead; else ++*live;
    }
}

int creature_spawn(sim *s, int def, vec3 pos, int raid) {
    if (def < 0 || def >= s->c->creature_count) return -1;
    int live, dead, slot = -1;
    count_creatures(s, &live, &dead);
    if (live >= MAX_LIVE) return -1;
    if (dead >= MAX_CORPSES) {
        int oldest = -1;
        for (int i = 0; i < MAX_CREATURES; i++)
            if (s->creatures[i].used && s->creatures[i].mode == CM_DEAD && (oldest < 0 || s->creatures[i].timer < s->creatures[oldest].timer)) oldest = i;
        corpse_remove(s, (u32)oldest);
    }
    for (int i = 0; i < MAX_CREATURES && slot < 0; i++) if (!s->creatures[i].used) slot = i;
    if (slot < 0) return -1;
    const creature_def *d = &s->c->creatures[def];
    creature *c = &s->creatures[slot];
    memset(c, 0, sizeof *c);
    c->used = 1;
    c->def = (u16)def;
    c->raid = raid != 0;
    c->body.pos = c->home = c->goal = pos;
    c->body.ground_body = PHYS_NONE;
    c->hp = d->hp;
    c->yaw = c->target_yaw = rng_range(&s->rng, -PI_F, PI_F);
    c->target_piece = NONE32;
    c->body_id = PHYS_NONE;
    c->group = (u16)(0x8000 | slot);             /* alone, callers put groups together */
    set_mode(c, raid ? CM_RAID : CM_IDLE, rng_range(&s->rng, 0.5f, 4));
    body_sync(s, (u32)slot);
    return slot;
}

static int place_ok(const sim *s, vec3 *pos, const creature_def *d, float water) {
    if (fabsf(pos->x) > WORLD_HALF - 20 || fabsf(pos->z) > WORLD_HALF - 20) return 0;
    *pos = ground_at(s, pos->x, pos->z);
    if (pos->y < water + 0.3f && !d->flying) return 0;
    if (terrain_normal(s->ground, pos->x, pos->z).y < 0.75f) return 0;
    if (d->flying) pos->y = maxf(pos->y, water) + 5;
    u32 hit;
    return !phys_sphere(s->phys, v3_add(*pos, v3(0, d->height * 0.5f + 0.6f, 0)), maxf(d->radius, d->height * 0.5f), OBSTACLES, &hit, 1);
}

static int in_view(const sim *s, vec3 pos) {
    const vec3 eye = player_eye(s), to = v3_norm(v3_sub(pos, eye));
    return v3_dot(to, look_dir(s->player.yaw, 0)) > 0.35f && line_clear(s, eye, v3_add(pos, v3(0, 1.5f, 0)), BODY_SOLID);
}

static int spawn_group(sim *s, int def, vec3 center, int count, int raid, float spread, float water) {
    const creature_def *d = &s->c->creatures[def];
    int first = -1, made = 0;
    for (int k = 0; k < count * 3 && made < count; k++) {
        vec3 p = v3(center.x + rng_range(&s->rng, -spread, spread), 0, center.z + rng_range(&s->rng, -spread, spread));
        if (k == 0) { p.x = center.x; p.z = center.z; }
        if (!place_ok(s, &p, d, water) || (!raid && in_view(s, p))) continue;
        const int i = creature_spawn(s, def, p, raid);
        if (i < 0) break;
        if (first < 0) first = i;
        s->creatures[i].group = (u16)first;
        s->creatures[i].home = center;
        made++;
    }
    return made;
}

static float time_factor(const creature_def *d, float light) {
    const float night = 1 - smoothf(0.35f, 0.9f, light);
    return lerpf(1, d->night_factor > 0 ? d->night_factor : 1, night);
}

static int group_size(sim *s, const creature_def *d) {
    return clampi((int)(d->group * rng_range(&s->rng, 0.6f, 1.4f) + 0.5f), 1, 8);
}

/* Scavengers hold camps and other places with loot, drones patrol the technical ones. */
static void spawn_at_pois(sim *s, const tick_ctx *t) {
    if (!s->layout) return;
    for (int k = 1; k < s->layout->poi_count; k++) {
        const poi *place = &s->layout->pois[k];
        const float dist = flat_dist(place->pos, s->player.body.pos);
        if (place->kind == POI_START || dist < 85 || dist > SPAWN_MAX || rng_f(&s->rng) > 0.4f) continue;
        const int technical = place->kind == POI_CLIMATE_STATION || place->kind == POI_FACTORY || place->kind == POI_RADIO_TOWER || place->kind == POI_BUNKER;
        const creature_mind mind = technical && rng_f(&s->rng) < 0.5f ? MIND_DRONE : MIND_HUMAN;
        int held = 0;
        for (int i = 0; i < MAX_CREATURES; i++)
            held += alive(&s->creatures[i]) && !s->creatures[i].raid && flat_dist(s->creatures[i].home, place->pos) < place->radius + 10;
        if (held) continue;
        int pick = -1;
        float total = 0;
        for (int d = 0; d < s->c->creature_count; d++) {
            const creature_def *def = &s->c->creatures[d];
            if (def->mind != mind || def->density <= 0) continue;
            total += def->density;
            if (rng_f(&s->rng) * total < def->density) pick = d;
        }
        if (pick < 0) continue;
        vec3 p = place->pos;
        for (int attempt = 0; attempt < 6; attempt++) {
            if (place_ok(s, &p, &s->c->creatures[pick], t->water) && !in_view(s, p)) {
                spawn_group(s, pick, p, maxi(group_size(s, &s->c->creatures[pick]), place->kind == POI_CAMP ? 3 : 1), 0, 8, t->water);
                return;
            }
            const float a = rng_range(&s->rng, 0, 2 * PI_F), r = place->radius * rng_f(&s->rng);
            p = v3(place->pos.x + r * cosf(a), 0, place->pos.z + r * sinf(a));
        }
    }
}

/* A density of 1 stands for ABUNDANCE groups per km2. The ring around the player holds about that many,
 * and refills about as fast as somebody walks through it. */
#define ABUNDANCE 2.5f
#define REFILL_SECONDS 45.0f
static void spawn_ambient(sim *s, const tick_ctx *t) {
    int live = 0, groups = 0;
    for (u32 i = 0; i < MAX_CREATURES; i++) {
        const creature *c = &s->creatures[i];
        if (!alive(c) || c->raid) continue;
        const float d = flat_dist(c->body.pos, s->player.body.pos);
        if (d > DESPAWN || (d > SPAWN_MAX + 20 && c->mode <= CM_WANDER && rng_f(&s->rng) < 0.1f && !in_view(s, c->body.pos))) { creature_free(s, i); continue; }
        live++;
        int first = 1;
        for (u32 k = 0; k < i && first; k++) first = !(alive(&s->creatures[k]) && !s->creatures[k].raid && s->creatures[k].group == c->group);
        groups += first;
    }
    if (live >= MAX_AMBIENT || s->raid_active >= RAID_FIRST_WAVE) return;
    spawn_at_pois(s, t);

    const float area = PI_F * (SPAWN_MAX * SPAWN_MAX - SPAWN_MIN * SPAWN_MIN) * 1e-6f;   /* km2 */
    const float a = rng_range(&s->rng, 0, 2 * PI_F), r = rng_range(&s->rng, SPAWN_MIN + 10, SPAWN_MAX);
    const vec3 at = v3(s->player.body.pos.x + r * cosf(a), 0, s->player.body.pos.z + r * sinf(a));
    if (fabsf(at.x) > WORLD_HALF - 30 || fabsf(at.z) > WORLD_HALF - 30) return;
    const u32 bit = 1u << terrain_biome(s->ground, at.x, at.z);
    float total = 0, open = 0;
    int pick = -1;
    for (int d = 0; d < s->c->creature_count; d++) {
        const creature_def *def = &s->c->creatures[d];
        const float want = def->density * time_factor(def, t->light) * area * ABUNDANCE;
        if (!(def->biomes & bit) || want <= 0) continue;
        total += want;
        int have = 0;
        for (int i = 0; i < MAX_CREATURES; i++) have += alive(&s->creatures[i]) && s->creatures[i].def == d;
        if ((float)have >= maxf(want, 1) * def->group) continue;     /* rare kinds: one group at a time */
        open += want;
        if (rng_f(&s->rng) * open < want) pick = d;
    }
    if (pick < 0 || (float)groups >= total + 1 || rng_f(&s->rng) > total * (SPAWN_TICKS * SIM_DT / REFILL_SECONDS)) return;
    vec3 p = at;
    u32 near;
    if (!place_ok(s, &p, &s->c->creatures[pick], t->water) || in_view(s, p)) return;
    if (phys_sphere(s->phys, p, 22, BODY_BIT(BODY_PIECE), &near, 1)) return;              /* not on the player's doorstep */
    spawn_group(s, pick, p, group_size(s, &s->c->creatures[pick]), 0, 7, t->water);
}

/* --- senses --- */

static float player_light(const sim *s, float light) {
    const item_stack *held = &s->player.bag[s->player.hotbar % HOTBAR];
    if (!stack_empty(held) && s->c->items[held->item].stats.v[STAT_light] > 0) return 1;   /* a torch gives you away */
    return light;
}

static senses sense(const sim *s, const creature *c, const tick_ctx *t) {
    const player *p = &s->player;
    senses out = { .dist = 1e9f, .player = p->body.pos };
    if (p->life.dead || s->cheats.noclip) return out;
    const creature_def *d = cdef(s, c);
    const vec3 eye = creature_eye(c, d), chest = player_chest(s), to = v3_sub(chest, eye);
    out.dist = v3_len(to);
    const float speed = sqrtf(p->body.vel.x * p->body.vel.x + p->body.vel.z * p->body.vel.z);
    const float steps = p->crouching ? speed * 0.8f : speed * 2.5f;               /* metres that footsteps carry */
    out.hears = out.dist < steps * clampf(d->hearing / 30, 0.2f, 2.5f);

    float range = d->sight * lerpf(0.3f, 1, player_light(s, t->light)) * t->haze;
    if (d->mind == MIND_DRONE) range = maxf(range, d->sight * 0.8f);               /* thermal cameras */
    if (p->crouching) range *= 0.55f;
    const int aware = c->mode == CM_CHASE || c->mode == CM_ATTACK || c->mode == CM_ALERT || c->mode == CM_RAID;
    if (aware) range *= 1.4f;
    if (out.dist > range) return out;
    const vec3 facing = look_dir(c->yaw, 0);
    const float cosine = (to.x * facing.x + to.z * facing.z) / maxf(flat_dist(chest, eye), 0.01f);
    if (!aware && cosine < (d->mind == MIND_PREY ? -0.5f : 0.35f) && out.dist > 3) return out;
    out.sees = line_clear(s, eye, chest, BODY_SOLID);
    return out;
}

static void call_group(sim *s, u32 i, float radius) {
    const creature *c = &s->creatures[i];
    sim_emit(s, EV_CREATURE_CALL, c->body.pos, i, c->def, radius);
    for (u32 k = 0; k < MAX_CREATURES; k++) {
        creature *o = &s->creatures[k];
        if (k == i || !alive(o) || o->mode == CM_CHASE || o->mode == CM_ATTACK || o->mode == CM_FLEE || o->mode == CM_RAID) continue;
        const int kin = o->group == c->group || (cdef(s, o)->mind == cdef(s, c)->mind && cdef(s, c)->mind >= MIND_HUMAN);
        if (!kin || v3_dist(o->body.pos, c->body.pos) > radius) continue;
        if (cdef(s, c)->mind == MIND_PREY) {
            const vec3 away = v3_norm(v3_sub(o->body.pos, s->player.body.pos));
            o->goal = v3_mad(o->body.pos, v3(away.x, 0, away.z), 35);
            set_mode(o, CM_FLEE, rng_range(&s->rng, 5, 9));
        } else if (cdef(s, o)->mind == MIND_PREDATOR) set_mode(o, CM_ALERT, rng_range(&s->rng, 1, 5));
        else set_mode(o, CM_CHASE, 8);
    }
}

void noise_at(sim *s, vec3 pos, float loudness) {
    if (loudness <= 0) return;
    if (!s->raid_active && loudness >= 30) s->raid_heat = minf(s->raid_heat + loudness * 0.0008f, RAID_HEAT_FULL * 1.5f);
    for (int i = 0; i < MAX_CREATURES; i++) {
        creature *c = &s->creatures[i];
        if (!alive(c) || c->mode >= CM_CHASE) continue;
        const creature_def *d = cdef(s, c);
        const float dist = v3_dist(c->body.pos, pos), carry = loudness * clampf(d->hearing / 30, 0.2f, 2.5f);
        if (dist > carry || dist < 0.5f) continue;
        if (d->mind == MIND_PREY) {
            const vec3 away = v3_norm(v3_sub(c->body.pos, pos));
            c->goal = v3_mad(c->body.pos, v3(away.x, 0, away.z), 40);
            set_mode(c, CM_FLEE, 6);
        } else if (d->mind == MIND_TERRITORIAL) {
            c->target_yaw = yaw_to(c->body.pos, pos);
            if (c->mode != CM_ALERT) set_mode(c, CM_IDLE, 3);
        } else {
            /* The further away, the vaguer the idea of where it was */
            const float blur = dist * 0.12f;
            c->goal = v3_add(pos, v3(rng_range(&s->rng, -blur, blur), 0, rng_range(&s->rng, -blur, blur)));
            set_mode(c, CM_SEARCH, minf(6 + dist / maxf(d->speed, 1), 40));
        }
    }
}

/* --- damage --- */

static void hurt(sim *s, u32 i, float dmg, damage_type type, vec3 from, int by_player, int burning) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    dmg *= 1 - clampf(d->resist[type], 0, 1);
    if (dmg <= 0) return;
    c->hp -= dmg;
    if (c->hp <= 0) { creature_die(s, i, by_player); return; }
    if (burning) return;
    if (type == DMG_FIRE) c->burn = maxf(c->burn, 4);
    /* A blow that takes a good part of its health stops it for a moment. Shocks do so more easily, machines most of all. */
    const float share = dmg / maxf(d->hp, 1) * (type == DMG_BLUNT || type == DMG_EXPLOSIVE ? 1.6f : 1);
    float stun = share > 0.15f ? minf(0.25f + share, 1.2f) : 0;
    if (type == DMG_SHOCK) stun = maxf(stun, d->mind == MIND_DRONE ? 1.5f : 0.6f);
    if (stun > c->stun) { c->stun = stun; set_anim(c, ANIM_HIT); c->anim_time = 0; }
    const vec3 push = v3_norm(v3_sub(c->body.pos, from));
    c->body.vel = v3_mad(c->body.vel, v3(push.x, 0, push.z), minf(share * 8, 5));

    if (c->mode == CM_RAID) return;
    if (d->mind == MIND_PREY || (d->mind == MIND_PREDATOR && c->hp < d->hp * 0.25f) || (harmless(d) && d->mind == MIND_DRONE)) {
        c->goal = v3_mad(c->body.pos, v3(push.x, 0, push.z), 45);
        const int was = c->mode;
        set_mode(c, CM_FLEE, 8);
        if (d->mind == MIND_PREY && was != CM_FLEE) call_group(s, i, 40);
    } else if (by_player && c->mode != CM_CHASE && c->mode != CM_ATTACK && c->mode != CM_ALERT) {
        set_mode(c, CM_CHASE, 9);
        call_group(s, i, 45);
    } else if (d->mind == MIND_TERRITORIAL) set_mode(c, CM_CHASE, 9);
}

void creature_damage(sim *s, u32 creature_index, float dmg, damage_type type, vec3 from, int by_player) {
    if (creature_index >= MAX_CREATURES || !alive(&s->creatures[creature_index]) || dmg <= 0 || type >= DMG_COUNT) return;
    const creature *c = &s->creatures[creature_index];
    const float shown = dmg * (1 - clampf(cdef(s, c)->resist[type], 0, 1));
    sim_emit(s, EV_HIT_CREATURE, v3_add(c->body.pos, v3(0, cdef(s, c)->height * 0.6f, 0)), creature_index, (u16)type, shown);
    hurt(s, creature_index, dmg, type, from, by_player, 0);
}

/* --- navigation --- */

/* Free of anything it would bump into at knee height and at both shoulders. */
static int walk_clear(const sim *s, vec3 from, vec3 to, float radius) {
    vec3 d = v3_sub(to, from);
    const float l = v3_len(d);
    if (l < 0.1f) return 1;
    d = v3_mul(d, 1 / l);
    const float reach = maxf(l - 0.2f, 0.05f);
    for (int side = -1; side <= 1; side += 2) {
        const vec3 o = v3_add(from, v3(-d.z * radius * (float)side, STEP_HEIGHT + 0.15f, d.x * radius * (float)side));
        ray_hit h;
        if (phys_raycast(s->phys, o, d, reach, OBSTACLES, PHYS_NONE, &h)) return 0;
    }
    return 1;
}

enum { NAV_N = 44, NAV_CELLS = NAV_N * NAV_N, NAV_BUDGET = 420 };
typedef struct nav_grid { float g[NAV_CELLS], f[NAV_CELLS], y[NAV_CELLS]; u16 parent[NAV_CELLS]; u8 state[NAV_CELLS]; u16 heap[NAV_CELLS]; int heap_n; } nav_grid;

static void heap_push(nav_grid *n, u16 cell) {
    int i = n->heap_n++;
    while (i > 0 && n->f[n->heap[(i - 1) / 2]] > n->f[cell]) { n->heap[i] = n->heap[(i - 1) / 2]; i = (i - 1) / 2; }
    n->heap[i] = cell;
}
static u16 heap_pop(nav_grid *n) {
    const u16 top = n->heap[0], last = n->heap[--n->heap_n];
    int i = 0;
    for (;;) {
        int k = i * 2 + 1;
        if (k >= n->heap_n) break;
        if (k + 1 < n->heap_n && n->f[n->heap[k + 1]] < n->f[n->heap[k]]) k++;
        if (n->f[n->heap[k]] >= n->f[last]) break;
        n->heap[i] = n->heap[k];
        i = k;
    }
    n->heap[i] = last;
    return top;
}

static int nav_stand(const sim *s, float x, float z, float from_y, const creature_def *d, float water, float *y) {
    ray_hit h;
    const float top = from_y + STEP_HEIGHT + 0.5f;
    if (!phys_raycast(s->phys, v3(x, top, z), v3(0, -1, 0), 4, BODY_SOLID, PHYS_NONE, &h)) return 0;
    if (h.t < 0.4f || h.pos.y < water - 1) return 0;
    const float space = maxf(d->height - STEP_HEIGHT, 0.4f), width = minf(d->radius * 0.9f, 0.6f);
    const box b = { { 0, STEP_HEIGHT + space * 0.5f, 0 }, { width, space * 0.5f, width } };
    u32 hit;
    *y = h.pos.y;
    return !phys_overlap(s->phys, h.pos, 0, &b, 1, OBSTACLES, 0, &hit, 1);
}

/* A* over 1 m cells around the creature. Gives the furthest point of the path it can walk to directly.
 * Returns 1 when the path arrives, 0 when it only gets closer. */
static int nav_path(const sim *s, const creature *c, vec3 to, float water, vec3 *way) {
    nav_grid n;
    memset(n.state, 0, sizeof n.state);
    n.heap_n = 0;
    const creature_def *d = cdef(s, c);
    const vec3 at = c->body.pos;
    const float ox = at.x - NAV_N / 2, oz = at.z - NAV_N / 2;
    const float gx = clampf(to.x - ox, 0, NAV_N - 1), gz = clampf(to.z - oz, 0, NAV_N - 1);
    const u16 start = (NAV_N / 2) * NAV_N + NAV_N / 2;
    n.g[start] = 0;
    n.f[start] = hypotf(gx - NAV_N / 2, gz - NAV_N / 2);
    n.y[start] = at.y;
    n.parent[start] = start;
    n.state[start] = 1;
    heap_push(&n, start);
    u16 best = start;
    float best_left = n.f[start];
    int arrived = 0;
    for (int spent = 0; n.heap_n && spent < NAV_BUDGET && !arrived; spent++) {
        const u16 cell = heap_pop(&n);
        if (n.state[cell] == 2) continue;
        n.state[cell] = 2;
        const int cx = cell % NAV_N, cz = cell / NAV_N;
        const float left = hypotf((float)cx - gx, (float)cz - gz);
        if (left < best_left - 0.01f) { best_left = left; best = cell; }
        if (left < 1.1f) { arrived = 1; best = cell; break; }
        for (int k = 0; k < 8; k++) {
            static const i8 dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dz[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
            const int nx = cx + dx[k], nz = cz + dz[k];
            if (nx < 0 || nz < 0 || nx >= NAV_N || nz >= NAV_N) continue;
            const u16 next = (u16)(nz * NAV_N + nx);
            if (n.state[next] >= 2) continue;
            /* No cutting of corners */
            if (k >= 4 && (n.state[cz * NAV_N + nx] == 3 || n.state[nz * NAV_N + cx] == 3)) continue;
            if (!n.state[next]) {
                float y;
                if (!nav_stand(s, ox + (float)nx, oz + (float)nz, n.y[cell], d, water, &y)) { n.state[next] = 3; continue; }
                n.y[next] = y;
                n.g[next] = 1e9f;
                n.state[next] = 1;
            }
            const float g = n.g[cell] + (k < 4 ? 1 : 1.414f) + fabsf(n.y[next] - n.y[cell]);
            if (g >= n.g[next]) continue;
            n.g[next] = g;
            n.f[next] = g + hypotf((float)nx - gx, (float)nz - gz);
            n.parent[next] = cell;
            if (n.heap_n < NAV_CELLS) heap_push(&n, next);
        }
    }
    for (u16 cell = best; ; cell = n.parent[cell]) {
        const vec3 p = v3(ox + (float)(cell % NAV_N), n.y[cell], oz + (float)(cell / NAV_N));
        *way = p;
        if (cell == start || n.parent[cell] == start || walk_clear(s, at, p, d->radius)) break;
    }
    return arrived;
}

/* Sets c->goal to the next point on the way to `to`. Returns 0 when there is no way. */
static int navigate(sim *s, creature *c, vec3 to, tick_ctx *t) {
    const creature_def *d = cdef(s, c);
    if (d->flying) { c->goal = to; return 1; }
    const vec3 at = c->body.pos;
    vec3 near = to;                              /* only the stretch ahead matters */
    const float dist = v3_dist(at, to);
    if (dist > 30) near = v3_lerp(at, to, 30 / dist);
    if (walk_clear(s, at, near, d->radius)) { c->goal = to; return 1; }
    const int underway = flat_dist(at, c->goal) > 0.8f && flat_dist(c->goal, to) > 1 && walk_clear(s, at, c->goal, d->radius);
    if (underway && (s->tick / THINK_TICKS + (u32)(c - s->creatures)) % 8) return 1;
    if (t->paths <= 0) return 1;                 /* another tick */
    t->paths--;
    vec3 way;
    const int arrives = nav_path(s, c, to, t->water, &way);
    c->goal = way;
    return arrives || flat_dist(way, at) > 1.2f;
}

/* Steers towards the goal, around whatever is close ahead. */
static void steer(const sim *s, creature *c, u32 index, const tick_ctx *t) {
    const creature_def *d = cdef(s, c);
    const vec3 at = c->body.pos;
    vec3 want = v3(c->goal.x - at.x, 0, c->goal.z - at.z);
    const float left = v3_len(want);
    if (left < 0.3f) return;
    want = v3_mul(want, 1 / left);
    for (u32 i = 0; i < MAX_CREATURES; i++) {    /* keep apart */
        const creature *o = &s->creatures[i];
        if (i == index || !alive(o)) continue;
        const float gap = d->radius + cdef(s, o)->radius + 0.4f, dist = flat_dist(at, o->body.pos);
        if (dist < gap && dist > 0.01f) want = v3_mad(want, v3((at.x - o->body.pos.x) / dist, 0, (at.z - o->body.pos.z) / dist), 1.2f * (1 - dist / gap));
    }
    const float base = atan2f(-want.x, -want.z), look = minf(left, 1.2f + d->radius + (c->mode >= CM_CHASE ? 1.2f : 0.4f));
    const float side = index & 1 ? 1 : -1;
    static const float turns[] = { 0, 0.5f, -0.5f, 1.0f, -1.0f, 1.6f, -1.6f, 2.3f, -2.3f };
    c->target_yaw = base;
    for (size_t k = 0; k < COUNT(turns); k++) {
        const float yaw = base + turns[k] * side;
        const vec3 dir = look_dir(yaw, 0), ahead = v3_mad(at, dir, look);
        const float land = terrain_height(s->ground, ahead.x, ahead.z);
        if (!d->flying && (land < t->water - 1 || land - at.y > look * 1.4f)) continue;
        if (!walk_clear(s, at, v3(ahead.x, d->flying ? at.y : maxf(land, at.y), ahead.z), d->radius * 0.8f)) continue;
        c->target_yaw = yaw;
        return;
    }
}

/* --- attacks --- */

static int bad_luck(sim *s, float chance) { return chance > 0 && rng_f(&s->rng) < chance; }

static void bite_player(sim *s, const creature *c, const creature_def *d) {
    player_damage(s, d->damage, d->damage_type < DMG_COUNT ? d->damage_type : DMG_BLUNT, c->body.pos);
    if (s->cheats.god || s->player.life.dead) return;
    survival *l = &s->player.life;
    const float through = 1 - clampf(l->armor / 200, 0, 0.7f);
    if (bad_luck(s, d->bleed * through)) l->bleeding = minf(l->bleeding + 20, 100);
    if (bad_luck(s, d->infect * through)) l->infection = minf(l->infection + 12, 100);
    if (bad_luck(s, d->poison * through)) l->toxicity = minf(l->toxicity + 15, 100);
}

/* Distance to the surface of a piece, with the point that was hit. Something else in the way gives a large number. */
static float piece_distance(const sim *s, const creature *c, const creature_def *d, u32 piece_index, vec3 *at) {
    const piece *p = &s->pieces[piece_index];
    const vec3 eye = v3_add(c->body.pos, v3(0, minf(d->height * 0.6f, 1.2f), 0));
    vec3 mid = v3_add(p->pos, v3(0, 0.6f, 0));
    const phys_body *b = p->body < PHYS_MAX_BODIES ? phys_get(s->phys, p->body) : 0;
    if (b && b->box_count) mid = v3_add(b->pos, yaw_rotate(v3_mul(b->boxes[0].center, b->scale), b->yaw));
    if (!d->flying) mid.y = clampf(eye.y, mid.y - 1.2f, mid.y + 1.2f);
    const vec3 to = v3_sub(mid, eye);
    const float l = v3_len(to);
    ray_hit h;
    *at = mid;
    if (l < 0.05f) return 0;
    if (!phys_raycast(s->phys, eye, v3_mul(to, 1 / l), l + 0.5f, BODY_SOLID, PHYS_NONE, &h)) return l;
    *at = h.pos;
    return h.kind == BODY_PIECE && h.owner == piece_index ? h.t : 1e9f;
}

static void shoot(sim *s, u32 i, vec3 target) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    const vec3 muzzle = v3_mad(v3_add(c->body.pos, v3(0, d->height * (d->flying ? 0.4f : 0.75f), 0)), look_dir(c->yaw, 0), d->radius * 0.8f);
    const vec3 to = v3_sub(target, muzzle);
    const float dist = v3_len(to), moving = v3_len(s->player.body.vel);
    const float error = (1.6f + moving * 0.35f + (s->player.crouching ? 0.6f : 0)) * DEG;
    vec3 dir = v3_norm(v3_add(v3_mul(to, 1 / maxf(dist, 0.1f)), v3(rng_range(&s->rng, -error, error), rng_range(&s->rng, -error, error), rng_range(&s->rng, -error, error))));
    projectile p = { .damage_type = d->damage_type < DMG_COUNT ? d->damage_type : DMG_BULLET, .kind = PROJ_BULLET, .pos = muzzle, .damage = d->damage,
                     .gravity = GRAVITY, .item = NONE16, .thrown = EMPTY_STACK };
    float speed = 180;
    if (d->attack == ATTACK_BEAM) { p.kind = PROJ_PLASMA; p.gravity = 0; speed = 70; }
    else if (d->attack == ATTACK_BOW) { p.kind = PROJ_ARROW; speed = 45; }
    else if (d->attack == ATTACK_THROW) {
        speed = clampf(dist * 1.1f, 10, 24);
        p.kind = d->damage_type == DMG_EXPLOSIVE ? PROJ_GRENADE : d->damage_type == DMG_FIRE ? PROJ_MOLOTOV : PROJ_ARROW;
        if (p.kind != PROJ_ARROW) p.blast = 3.5f;
    }
    const float flight = dist / speed;
    dir.y += 0.5f * p.gravity * flight * flight / maxf(dist, 1);   /* aim over it */
    p.vel = v3_mul(v3_norm(dir), speed);
    p.life = p.kind == PROJ_GRENADE ? 2.5f : p.kind == PROJ_BULLET ? d->attack_range * 1.5f / speed : 6;
    projectile_launch(s, &p);
    sim_emit(s, EV_CREATURE_ATTACK, muzzle, i, c->def, 1)->pos2 = target;
    if (d->attack == ATTACK_GUN) noise_at(s, muzzle, 45);
}

static void attack_player(sim *s, u32 i, const senses *w) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    if (c->attack_timer > 0 || c->stun > 0 || harmless(d) || s->player.life.dead) return;
    if (ranged(d)) {
        if (!w->sees || w->dist > d->attack_range) return;
        const vec3 chest = player_chest(s);
        c->target_yaw = yaw_to(c->body.pos, chest);
        if (fabsf(remainderf(c->target_yaw - c->yaw, 2 * PI_F)) > 0.35f) return;
        c->attack_timer = 1 / d->attack_rate + (rng_f(&s->rng) < 0.2f ? 1.4f : 0);      /* bursts */
        set_anim(c, ANIM_ATTACK);
        c->anim_time = 0;
        shoot(s, i, chest);
        return;
    }
    const float reach = flat_dist(c->body.pos, s->player.body.pos) - d->radius - 0.35f, rise = s->player.body.pos.y - c->body.pos.y;
    if (reach > d->attack_range || rise > d->height + 0.6f || rise < -2.2f) return;
    c->attack_timer = 1 / d->attack_rate;
    set_anim(c, ANIM_ATTACK);
    c->anim_time = 0;
    c->target_piece = NONE32;
    sim_emit(s, EV_CREATURE_ATTACK, c->body.pos, i, c->def, 0)->pos2 = s->player.body.pos;
}

static void attack_piece(sim *s, u32 i, vec3 at, float dist) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    if (c->attack_timer > 0 || c->stun > 0 || harmless(d)) return;
    c->target_yaw = yaw_to(c->body.pos, at);
    if (ranged(d) && dist > 2) {
        if (dist > minf(d->attack_range, 25) || fabsf(remainderf(c->target_yaw - c->yaw, 2 * PI_F)) > 0.35f) return;
        c->attack_timer = 1 / d->attack_rate;
        set_anim(c, ANIM_ATTACK);
        c->anim_time = 0;
        shoot(s, i, at);
        return;
    }
    if (!ranged(d) && dist > d->attack_range + d->radius + 0.4f) return;
    c->attack_timer = 1 / minf(d->attack_rate, 1.5f);
    set_anim(c, ANIM_ATTACK);
    c->anim_time = 0;
    sim_emit(s, EV_CREATURE_ATTACK, c->body.pos, i, c->def, 0)->pos2 = at;
}

/* The blow lands a moment after the animation starts, so it can be dodged. */
static void land_blow(sim *s, u32 i) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    if (c->target_piece < (u32)s->piece_top && s->pieces[c->target_piece].used) {
        vec3 at;
        if (piece_distance(s, c, d, c->target_piece, &at) > maxf(d->attack_range, 2) + d->radius + 0.8f) return;
        const float dmg = shield_absorb(s, at, d->damage * (c->raid ? 2.0f : 1));   /* raiders bring tools */
        if (dmg <= 0) return;
        const u16 def = s->pieces[c->target_piece].def;
        const u32 target = c->target_piece;
        piece_damage(s, target, dmg, d->damage_type < DMG_COUNT ? d->damage_type : DMG_BLUNT);
        sim_emit(s, EV_HIT_PIECE, at, target, def, dmg);
        return;
    }
    if (ranged(d) || s->player.life.dead) return;
    const float reach = flat_dist(c->body.pos, s->player.body.pos) - d->radius - 0.35f;
    if (reach > d->attack_range * 1.25f + 0.2f || fabsf(s->player.body.pos.y - c->body.pos.y) > d->height + 1) return;
    if (!line_clear(s, creature_eye(c, d), player_chest(s), BODY_SOLID)) return;
    bite_player(s, c, d);
}

/* --- minds --- */

static vec3 around(sim *s, vec3 center, float lo, float hi) {
    const float a = rng_range(&s->rng, 0, 2 * PI_F), r = rng_range(&s->rng, lo, hi);
    const vec3 p = v3(clampf(center.x + r * cosf(a), -WORLD_HALF + 10, WORLD_HALF - 10), 0, clampf(center.z + r * sinf(a), -WORLD_HALF + 10, WORLD_HALF - 10));
    return ground_at(s, p.x, p.z);
}

static void idle_about(sim *s, creature *c, float radius) {
    const int there = flat_dist(c->body.pos, c->goal) < 1;
    if (c->mode != CM_IDLE && c->mode != CM_WANDER) { set_mode(c, CM_IDLE, rng_range(&s->rng, 1, 3)); return; }
    if (c->mode == CM_WANDER && !there && !c->body.touching_wall && c->timer > 0) return;
    if (c->mode == CM_WANDER) { set_mode(c, CM_IDLE, rng_range(&s->rng, 2, 9)); return; }
    if (c->timer > 0) return;
    c->goal = around(s, c->home, 0, radius);
    set_mode(c, CM_WANDER, 20);
}

static void start_flee(sim *s, u32 i, vec3 from) {
    creature *c = &s->creatures[i];
    const int fresh = c->mode != CM_FLEE;
    const float yaw = yaw_to(from, c->body.pos) + rng_range(&s->rng, -0.5f, 0.5f);
    c->goal = v3_mad(c->body.pos, look_dir(yaw, 0), 35);
    set_mode(c, CM_FLEE, rng_range(&s->rng, 5, 8));
    if (fresh && cdef(s, c)->mind == MIND_PREY) call_group(s, i, 35);
}

static void think_prey(sim *s, u32 i, const senses *w) {
    creature *c = &s->creatures[i];
    if (w->sees || w->hears || w->dist < 5) { start_flee(s, i, w->player); return; }
    if (c->mode == CM_FLEE) {
        if (c->timer > 0) return;
        c->home = c->body.pos;                   /* the herd meets where it ends up */
        for (int k = 0; k < MAX_CREATURES; k++)
            if (alive(&s->creatures[k]) && s->creatures[k].group == c->group) { c->home = s->creatures[k].body.pos; break; }
    }
    idle_about(s, c, 14);
}

static int pack_near(const sim *s, const creature *c, float radius) {
    int n = 0;
    for (int k = 0; k < MAX_CREATURES; k++)
        n += alive(&s->creatures[k]) && s->creatures[k].group == c->group && v3_dist(s->creatures[k].body.pos, c->body.pos) < radius;
    return n;
}

static void lose_track(sim *s, creature *c, const senses *w) {
    c->goal = w->dist < 1e8f ? w->player : c->body.pos;
    set_mode(c, CM_SEARCH, rng_range(&s->rng, 6, 12));
}

static void think_predator(sim *s, u32 i, const senses *w, tick_ctx *t) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    const int noticed = w->sees || (w->hears && w->dist < 25);
    const float bold = 0.6f * (float)pack_near(s, c, 30) + (1 - t->light) * maxf(d->night_factor, 0.5f) + (d->hp > 150 ? 1 : 0);
    switch (c->mode) {
    case CM_FLEE:
        if (c->timer <= 0) { c->home = c->body.pos; idle_about(s, c, 25); }
        return;
    case CM_ALERT: {                             /* stalk: circle in from the sides, then rush */
        if (!noticed && c->timer < -6) { lose_track(s, c, w); return; }
        const vec3 back = v3_sub(c->body.pos, w->player);
        const float slot = ((float)(i % 5) - 2) * 0.5f, ring = clampf(w->dist * 0.75f, 7, 30);
        const vec3 behind = yaw_rotate(v3_norm(v3(back.x, 0, back.z)), slot * 0.4f);
        navigate(s, c, v3_mad(w->player, behind, ring), t);
        if ((c->timer <= 0 && bold > 0.9f && w->dist < 32) || w->dist < 5) { set_mode(c, CM_CHASE, 7); sim_emit(s, EV_CREATURE_CALL, c->body.pos, i, c->def, 0); }
        else if (c->timer <= -10) set_mode(c, CM_IDLE, 5);      /* not worth it alone */
        return;
    }
    case CM_CHASE:
        if (noticed) c->timer = maxf(c->timer, 5);
        else if (c->timer <= 0) { lose_track(s, c, w); return; }
        if (c->attack_timer > 0 && c->anim != ANIM_ATTACK && c->anim_time > 0.1f && rng_f(&s->rng) < 0.12f) { set_mode(c, CM_ALERT, rng_range(&s->rng, 1, 3)); return; }
        if (!navigate(s, c, w->player, t) && c->timer < 4) lose_track(s, c, w);
        return;
    case CM_SEARCH:
        if (noticed) break;
        if (c->timer <= 0 || flat_dist(c->body.pos, c->goal) < 1.5f) { c->home = c->body.pos; idle_about(s, c, 25); }
        return;
    default: break;
    }
    if (noticed) { set_mode(c, CM_ALERT, rng_range(&s->rng, 1.5f, 6) * (t->light > 0.5f ? 1 : 0.5f)); call_group(s, i, 45); }
    else idle_about(s, c, 25);
}

static void think_territorial(sim *s, u32 i, const senses *w, tick_ctx *t) {
    creature *c = &s->creatures[i];
    const float strayed = flat_dist(c->body.pos, c->home);
    switch (c->mode) {
    case CM_ALERT:
        c->target_yaw = yaw_to(c->body.pos, w->player);
        if (w->dist > 20) idle_about(s, c, 12);
        else if (c->timer <= 0 || w->dist < 5) { set_mode(c, CM_CHASE, 8); call_group(s, i, 15); }
        return;
    case CM_CHASE:
        if (w->sees) c->timer = maxf(c->timer, 3);
        if (strayed > 45 || c->timer <= 0 || w->dist > 60 || !navigate(s, c, w->player, t)) { c->goal = c->home; set_mode(c, CM_WANDER, 15); }
        return;
    default: break;
    }
    if (strayed < 40 && w->dist < 14 && (w->sees || w->hears)) {
        set_mode(c, CM_ALERT, 2.5f);
        c->goal = c->body.pos;
        sim_emit(s, EV_CREATURE_CALL, c->body.pos, i, c->def, 14);
        return;
    }
    idle_about(s, c, 12);
}

/* A place within a few steps that the player can't see, best one it can walk to directly. */
static int find_cover(sim *s, const creature *c, const creature_def *d, const tick_ctx *t, vec3 *out) {
    const vec3 eye = player_eye(s);
    float best = 1e9f;
    const float turn = rng_range(&s->rng, 0, 0.5f);
    for (int k = 0; k < 14; k++) {
        const float a = turn + (float)k * 2 * PI_F / 14, r = 4 + 3.2f * (float)(k % 3);
        vec3 p = ground_at(s, c->body.pos.x + r * cosf(a), c->body.pos.z + r * sinf(a));
        if (fabsf(p.y - c->body.pos.y) > 3 || flat_dist(p, s->player.body.pos) < 6) continue;
        if (line_clear(s, v3_add(p, v3(0, d->height * 0.7f, 0)), eye, BODY_SOLID)) continue;
        const float score = r + (walk_clear(s, c->body.pos, p, d->radius) ? 0 : 8);
        if (score >= best || !nav_stand(s, p.x, p.z, p.y, d, t->water, &p.y)) continue;
        best = score;
        *out = p;
    }
    return best < 1e8f;
}

/* Keeps its distance and moves sideways while shooting. */
static void strafe(sim *s, creature *c, const creature_def *d, u32 i) {
    const vec3 from = s->player.body.pos;
    const float dist = flat_dist(c->body.pos, from), keep = clampf(dist, minf(6, d->attack_range * 0.4f), d->attack_range * 0.8f);
    const float turn = ((s->tick / 150 + i) & 1 ? 1 : -1) * 3.5f / maxf(keep, 3);
    const vec3 out = yaw_rotate(v3_norm(v3(c->body.pos.x - from.x, 0, c->body.pos.z - from.z)), turn);
    const vec3 p = v3_mad(from, out, keep);
    c->goal = v3(p.x, c->body.pos.y, p.z);
}

static void think_human(sim *s, u32 i, const senses *w, tick_ctx *t) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    switch (c->mode) {
    case CM_CHASE:
        if (w->sees) c->timer = maxf(c->timer, 6);
        if (c->timer <= 0) { lose_track(s, c, w); return; }
        if (ranged(d) && w->sees && w->dist < d->attack_range * 0.85f) { set_mode(c, CM_ATTACK, rng_range(&s->rng, 2, 5)); strafe(s, c, d, i); return; }
        if (!navigate(s, c, w->player, t) && c->timer < 3) lose_track(s, c, w);
        return;
    case CM_ATTACK:
        if (!w->sees || w->dist > d->attack_range) { set_mode(c, CM_CHASE, 7); return; }
        strafe(s, c, d, i);
        if (c->timer > 0) return;
        if (find_cover(s, c, d, t, &c->goal)) set_mode(c, CM_ALERT, rng_range(&s->rng, 2, 4));
        else c->timer = 2;
        return;
    case CM_ALERT:                               /* behind cover */
        if (c->timer <= 0 || w->dist < 4) set_mode(c, CM_CHASE, 7);
        return;
    case CM_SEARCH:
        if (w->sees) break;
        if (c->timer <= 0 || flat_dist(c->body.pos, c->goal) < 1.5f) { c->goal = c->home; set_mode(c, CM_WANDER, 40); }
        return;
    case CM_FLEE:
        if (c->timer > 0) return;
        break;
    default: break;
    }
    if (w->sees) { set_mode(c, CM_CHASE, 8); call_group(s, i, 50); }
    else if (w->hears) { c->goal = w->player; c->target_yaw = yaw_to(c->body.pos, w->player); set_mode(c, CM_SEARCH, 10); }
    else idle_about(s, c, 11);
}

static void scout_call(sim *s, u32 i, const tick_ctx *t) {
    creature *c = &s->creatures[i];
    call_group(s, i, 90);
    int pick = -1, n = 0, near = 0;
    for (int k = 0; k < MAX_CREATURES; k++) near += alive(&s->creatures[k]) && cdef(s, &s->creatures[k])->mind == MIND_DRONE && !is_scout(s, cdef(s, &s->creatures[k]));
    if (near >= 3) return;
    for (int d = 0; d < s->c->creature_count; d++) {
        const creature_def *def = &s->c->creatures[d];
        if (def->mind == MIND_DRONE && !is_scout(s, def) && rng_below(&s->rng, (u32)++n) == 0) pick = d;
    }
    if (pick < 0) return;
    const u32 count = 1 + rng_below(&s->rng, 2);
    for (u32 k = 0, sent = 0; k < 12 && sent < count; k++) {
        vec3 p = around(s, s->player.body.pos, 70, 100);
        if (!place_ok(s, &p, &s->c->creatures[pick], t->water) || in_view(s, p)) continue;
        const int made = creature_spawn(s, pick, p, 0);
        if (made < 0) return;
        sent++;
        s->creatures[made].group = c->group;
        s->creatures[made].home = c->home;
        set_mode(&s->creatures[made], CM_CHASE, 25);
    }
}

static void think_drone(sim *s, u32 i, const senses *w, tick_ctx *t) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    switch (c->mode) {
    case CM_ALERT:                               /* a scout watching its find */
        strafe(s, c, d, i);
        if (!w->sees) { if (c->timer < -5) lose_track(s, c, w); return; }
        if (c->timer <= 0) { scout_call(s, i, t); c->timer = 40; if (!harmless(d)) set_mode(c, CM_CHASE, 10); }
        return;
    case CM_CHASE: case CM_ATTACK:
        if (w->sees) {
            c->timer = maxf(c->timer, 8);
            if (w->dist < d->attack_range * 0.8f) { c->mode = CM_ATTACK; strafe(s, c, d, i); }
            else { c->mode = CM_CHASE; c->goal = w->player; }
        } else if (c->timer <= 0) lose_track(s, c, w);
        else c->goal = w->player;
        return;
    case CM_SEARCH:
        if (w->sees) break;
        if (c->timer <= 0 || flat_dist(c->body.pos, c->goal) < 3) { c->goal = c->home; set_mode(c, CM_WANDER, 30); }
        return;
    case CM_FLEE:
        if (c->timer > 0) return;
        break;
    default: break;
    }
    if (w->sees && is_scout(s, d)) { set_mode(c, CM_ALERT, 3); sim_emit(s, EV_CREATURE_CALL, c->body.pos, i, c->def, 0); }
    else if (w->sees) { set_mode(c, CM_CHASE, 10); call_group(s, i, 70); }
    else idle_about(s, c, 35);
}

/* --- raids --- */

/* The climate core belongs to the world, not to anybody's base. */
static int base_piece(const sim *s, int i) { return s->pieces[i].used && s->c->pieces[s->pieces[i].def].device != DEVICE_CLIMATE_CORE; }

/* The bed marks the base, else the piece closest to the player. */
static int base_anchor(const sim *s, vec3 *out) {
    const player *p = &s->player;
    if (p->bed_piece < (u32)s->piece_top && s->pieces[p->bed_piece].used) { *out = s->pieces[p->bed_piece].pos; return 1; }
    float best = 1e18f;
    for (int i = 0; i < s->piece_top; i++) {
        if (!base_piece(s, i)) continue;
        const vec3 d = v3_sub(s->pieces[i].pos, p->body.pos);
        const float l = v3_dot(d, d);
        if (l < best) { best = l; *out = s->pieces[i].pos; }
    }
    return best < 1e17f;
}

/* Doors, turrets and storage draw raiders more than bare walls. */
static u32 raid_pick(const sim *s, const creature *c) {
    u32 pick = NONE32;
    float best = 1e9f;
    for (int i = 0; i < s->piece_top; i++) {
        const piece *p = &s->pieces[i];
        if (!base_piece(s, i)) continue;
        const vec3 d = v3_sub(p->pos, c->body.pos);
        float score = d.x * d.x + d.z * d.z;
        if (score > 90 * 90) continue;
        const piece_def *def = &s->c->pieces[p->def];
        if (def->shape == SHAPE_FOUNDATION || def->shape == SHAPE_FLOOR || def->shape == SHAPE_ROOF) continue;
        score = sqrtf(score) + (fabsf(d.y) > 2.5f && !cdef(s, c)->flying ? 40 : 0);
        if (def->device == DEVICE_TURRET) score -= 14;
        else if (def->shape == SHAPE_DOOR && !p->open) score -= 10;
        else if (def->device == DEVICE_SHIELD || def->device == DEVICE_CONTAINER || def->device == DEVICE_GENERATOR) score -= 6;
        if (score < best) { best = score; pick = (u32)i; }
    }
    return pick;
}

static void think_raider(sim *s, u32 i, const senses *w, tick_ctx *t) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    const float interest = ranged(d) ? minf(d->attack_range * 0.8f, 30) : 14;
    if (w->sees && w->dist < interest) {
        c->target_piece = NONE32;
        if (ranged(d) && w->dist < d->attack_range * 0.8f) strafe(s, c, d, i);
        else navigate(s, c, w->player, t);
        return;
    }
    if (c->target_piece < (u32)s->piece_top && s->pieces[c->target_piece].used) {
        vec3 at;
        const float dist = piece_distance(s, c, d, c->target_piece, &at);
        if (dist < (ranged(d) ? minf(d->attack_range, 18) : d->attack_range + d->radius + 0.3f)) { c->goal = c->body.pos; return; }
    } else {
        c->target_piece = NONE32;
        if (t->picks <= 0) return;
        t->picks--;
        c->target_piece = raid_pick(s, c);
        if (c->target_piece == NONE32) {         /* nothing left to break */
            if (w->dist < 1e8f && !navigate(s, c, w->player, t)) c->goal = w->player;
            return;
        }
    }
    const vec3 to = s->pieces[c->target_piece].pos;
    if (navigate(s, c, to, t)) return;
    /* No way in: break what stands in between */
    const vec3 eye = v3_add(c->body.pos, v3(0, minf(d->height * 0.6f, 1.2f), 0));
    vec3 dir = v3_sub(to, eye);
    dir = v3_norm(v3(dir.x, 0, dir.z));
    ray_hit h;
    if (phys_raycast(s->phys, eye, dir, 40, BODY_SOLID, PHYS_NONE, &h) && h.kind == BODY_PIECE) { c->target_piece = h.owner; c->goal = h.pos; }
    else c->goal = around(s, c->body.pos, 3, 8);
}

static void raid_wave(sim *s, vec3 base, int wave, int waves, const tick_ctx *t) {
    const float strength = s->raid_heat;
    float budget = strength * (0.7f + 0.6f * (float)wave / (float)waves) / sqrtf((float)waves);
    const float side = rng_range(&s->rng, 0, 2 * PI_F);
    float cheapest = 1e9f;
    for (int d = 0; d < s->c->creature_count; d++) if (s->c->creatures[d].raid_cost > 0) cheapest = minf(cheapest, s->c->creatures[d].raid_cost);
    budget = maxf(budget, cheapest);
    int made = 0;
    for (int attempt = 0; attempt < 60 && budget >= cheapest && made < 20; attempt++) {
        int pick = -1, n = 0;
        for (int d = 0; d < s->c->creature_count; d++) {
            const float cost = s->c->creatures[d].raid_cost;
            /* The strongest only join raids that can afford several of them */
            if (cost <= 0 || cost > budget || (cost > cheapest * 1.5f && cost > strength * 0.4f)) continue;
            if (rng_below(&s->rng, (u32)++n) == 0) pick = d;
        }
        if (pick < 0) break;
        const float a = side + rng_range(&s->rng, -0.45f, 0.45f) + (made % 4 == 3 ? PI_F : 0), r = rng_range(&s->rng, 52, 75);
        vec3 p = v3(base.x + r * cosf(a), 0, base.z + r * sinf(a));
        if (!place_ok(s, &p, &s->c->creatures[pick], t->water)) continue;
        const int i = creature_spawn(s, pick, p, 1);
        if (i < 0) break;
        s->creatures[i].home = base;
        s->creatures[i].group = 0x7fff;
        budget -= s->c->creatures[pick].raid_cost;
        made++;
    }
}

static int has_alarm(const sim *s) {
    for (int i = 0; i < s->device_top; i++) {
        const device *d = &s->devices[i];
        if (d->used && d->kind == DEVICE_ALARM && d->satisfied >= 0.5f && d->piece < MAX_PIECES && s->pieces[d->piece].on) return 1;
    }
    return 0;
}

void raid_start(sim *s, float strength) {
    if (s->raid_active) return;
    s->raid_active = RAID_WARNING;
    s->player.life.sleeping = 0;
    s->raid_heat = clampf(strength, 1, 1000);
    const int alarm = has_alarm(s);
    s->raid_timer = alarm ? 90 : 30;
    sim_message(s, alarm ? "ALARM: raiders are on their way" : "You hear distant engines. Someone is coming");
}

static void raid_end(sim *s, int beaten) {
    vec3 base = s->player.body.pos;
    base_anchor(s, &base);
    for (u32 i = 0; i < MAX_CREATURES; i++) {
        creature *c = &s->creatures[i];
        if (!alive(c) || !c->raid) continue;
        c->raid = 0;
        c->target_piece = NONE32;
        start_flee(s, i, base);
        c->timer = 25;
    }
    s->raid_active = RAID_NONE;
    s->raid_timer = 0;
    s->raid_heat = 0;
    s->stats.raids_survived++;
    sim_emit(s, EV_RAID_END, base, NONE32, 0, (float)beaten);
    sim_message(s, beaten ? "The raid is beaten" : "The raiders pull back");
}

static float base_value(const sim *s) {
    float value = 0;
    for (int i = 0; i < s->piece_top; i++) {
        if (!base_piece(s, i)) continue;
        const piece_def *d = &s->c->pieces[s->pieces[i].def];
        value += 1 + 2.0f * d->tier + (d->device != DEVICE_NONE ? 6 : 0);
    }
    return value;
}

static void raid_tick(sim *s, const tick_ctx *t) {
    if (!s->raid_active) {
        if (s->tick % HEAT_TICKS) return;
        const float value = base_value(s), days = HEAT_TICKS * SIM_DT / DAY_SECONDS;
        float shown = 0;                         /* running machines are heard and seen from afar */
        for (int i = 0; i < s->device_top; i++) {
            const device *d = &s->devices[i];
            if (!d->used || !d->active || d->piece >= MAX_PIECES || !s->pieces[d->piece].used) continue;
            const piece_def *def = &s->c->pieces[s->pieces[d->piece].def];
            shown += def->noise * 0.2f + maxf(def->heat, 0) * 0.002f;
        }
        const float gain = value < 15 ? 0 : 8 + minf(value * 0.08f, 40) + minf(shown, 30);
        s->raid_heat = clampf(s->raid_heat + (gain - s->raid_heat * 0.12f) * days, 0, RAID_HEAT_FULL * 1.5f);
        vec3 base;
        if (s->raid_heat < RAID_HEAT_FULL || day_index(s->time) < RAID_FIRST_DAY || value < 15 || s->player.life.dead) return;
        if (!base_anchor(s, &base) || flat_dist(base, s->player.body.pos) > 150) return;   /* never behind the player's back */
        raid_start(s, 4 + minf(value * 0.04f, 40) + 0.8f * (float)day_index(s->time));
        return;
    }
    s->raid_timer -= SIM_DT;
    vec3 base = s->player.body.pos;
    const int waves = clampi(1 + (int)(s->raid_heat / 12), 1, 5);
    if (s->raid_active == RAID_WARNING) {
        if (s->raid_timer > 0) return;
        base_anchor(s, &base);
        s->raid_active = RAID_FIRST_WAVE;
        s->raid_timer = RAID_LIMIT;
        sim_emit(s, EV_RAID_START, base, NONE32, (u16)waves, s->raid_heat);
        raid_wave(s, base, 0, waves, t);
        return;
    }
    if (s->tick % 30) return;
    int left = 0;
    for (int i = 0; i < MAX_CREATURES; i++) left += alive(&s->creatures[i]) && s->creatures[i].raid;
    const int wave = s->raid_active - RAID_FIRST_WAVE + 1;       /* waves sent so far */
    if (wave < waves && (left == 0 || (float)wave * RAID_WAVE_GAP < RAID_LIMIT - s->raid_timer)) {
        base_anchor(s, &base);
        s->raid_active++;
        sim_message(s, "Wave %d of %d", wave + 1, waves);
        raid_wave(s, base, wave, waves, t);
        return;
    }
    if (left == 0) raid_end(s, 1);
    else if (s->raid_timer <= 0) raid_end(s, 0);
}

/* --- one creature --- */

static void move(sim *s, creature *c, const creature_def *d, float dt, const tick_ctx *t) {
    float speed = 0;
    switch (c->mode) {
    case CM_WANDER: speed = d->speed; break;
    case CM_SEARCH: speed = d->speed * 1.4f; break;
    case CM_ALERT: speed = d->mind == MIND_TERRITORIAL ? 0 : d->mind == MIND_HUMAN ? d->run_speed : d->speed * 1.5f; break;
    case CM_ATTACK: speed = d->speed * 1.2f; break;
    case CM_CHASE: case CM_FLEE: case CM_RAID: speed = d->run_speed; break;
    default: break;
    }
    if (flat_dist(c->body.pos, c->goal) < 0.35f || c->stun > 0) speed = 0;
    /* Biting distance is close enough */
    if (c->mode >= CM_CHASE && c->mode != CM_FLEE && !d->flying && flat_dist(c->body.pos, s->player.body.pos) < d->radius + 0.35f + d->attack_range * 0.4f &&
        !ranged(d) && c->target_piece == NONE32 && !s->player.life.dead) speed = 0;
    if (c->anim == ANIM_ATTACK && !d->flying) speed *= 0.35f;

    const float turn = remainderf(c->target_yaw - c->yaw, 2 * PI_F), rate = (c->mode >= CM_CHASE ? 7 : 3.5f) * dt;
    if (c->stun <= 0) c->yaw = remainderf(c->yaw + clampf(turn, -rate, rate), 2 * PI_F);
    if (fabsf(turn) > 1.2f) speed *= 0.3f;                      /* turn first */
    /* Shooters face the player but walk sideways, everything else goes where it looks */
    vec3 dir = look_dir(c->yaw, 0);
    if (ranged(d) && (c->mode == CM_ATTACK || c->mode == CM_RAID)) dir = v3_norm(v3(c->goal.x - c->body.pos.x, 0, c->goal.z - c->body.pos.z));
    const float grip = minf((c->body.grounded || d->flying ? 9 : 1) * dt, 1);
    c->body.vel.x = lerpf(c->body.vel.x, dir.x * speed, grip);
    c->body.vel.z = lerpf(c->body.vel.z, dir.z * speed, grip);
    if (d->flying) {
        const float land = maxf(terrain_height(s->ground, c->body.pos.x, c->body.pos.z), t->water);
        float height = c->mode == CM_ATTACK || c->mode == CM_CHASE || c->mode == CM_RAID ? 4.5f : 7;
        if (c->body.touching_wall) height += 6;                 /* up and over */
        const float bob = 0.3f * sinf((float)(s->tick % 377) * 0.01667f + (float)c->group);
        c->body.vel.y = lerpf(c->body.vel.y, clampf((land + height + bob - c->body.pos.y) * 1.5f, -4, 5), minf(4 * dt, 1));
    } else c->body.vel.y = maxf(c->body.vel.y - GRAVITY * dt, -50);
    phys_capsule_move(s->phys, &c->body, d->radius, d->height, d->flying ? 0 : STEP_HEIGHT, dt, BODY_SOLID, c->body_id);
    /* Never lost under the ground or over the edge */
    c->body.pos.x = clampf(c->body.pos.x, -WORLD_HALF + 2, WORLD_HALF - 2);
    c->body.pos.z = clampf(c->body.pos.z, -WORLD_HALF + 2, WORLD_HALF - 2);
    const float floor_y = terrain_height(s->ground, c->body.pos.x, c->body.pos.z);
    if (c->body.pos.y < floor_y - 1) { c->body.pos.y = floor_y; c->body.vel.y = 0; }

    if ((c->anim == ANIM_ATTACK && c->anim_time < minf(0.8f, 1 / d->attack_rate)) || (c->anim == ANIM_HIT && c->stun > 0)) return;
    const float pace = sqrtf(c->body.vel.x * c->body.vel.x + c->body.vel.z * c->body.vel.z);
    set_anim(c, pace < 0.25f ? ANIM_IDLE : pace < (d->speed + d->run_speed) * 0.5f ? ANIM_WALK : ANIM_RUN);
}

static void creature_tick(sim *s, u32 i, float dt, int far, tick_ctx *t) {
    creature *c = &s->creatures[i];
    const creature_def *d = cdef(s, c);
    const float anim_before = c->anim_time;
    c->timer -= dt;
    c->anim_time += dt;
    c->attack_timer = maxf(c->attack_timer - dt, 0);
    c->stun = maxf(c->stun - dt, 0);
    if (c->burn > 0) {
        c->burn = maxf(c->burn - dt, 0);
        hurt(s, i, 7 * dt, DMG_FIRE, c->body.pos, 1, 1);
        if (!alive(c)) return;
    }
    const int think = far || (s->tick + i) % THINK_TICKS == 0;
    if (think) {
        const senses w = sense(s, c, t);
        if (c->burn > 0 && c->mode != CM_RAID && d->mind <= MIND_TERRITORIAL && c->mode != CM_FLEE) start_flee(s, i, w.player);
        else if (c->mode == CM_RAID) think_raider(s, i, &w, t);
        else switch (d->mind) {
        case MIND_PREY: think_prey(s, i, &w); break;
        case MIND_PREDATOR: think_predator(s, i, &w, t); break;
        case MIND_TERRITORIAL: think_territorial(s, i, &w, t); break;
        case MIND_HUMAN: think_human(s, i, &w, t); break;
        default: think_drone(s, i, &w, t); break;
        }
        const int angry = c->mode == CM_CHASE || c->mode == CM_ATTACK || (c->mode == CM_RAID && c->target_piece == NONE32);
        if (angry) attack_player(s, i, &w);
        else if (c->mode == CM_RAID && c->target_piece < (u32)s->piece_top && s->pieces[c->target_piece].used) {
            vec3 at;
            const float dist = piece_distance(s, c, d, c->target_piece, &at);
            if (dist < 1e8f) attack_piece(s, i, at, dist);
        }
    }
    if ((far || (s->tick + i) % STEER_TICKS == 0) && c->mode != CM_IDLE && flat_dist(c->goal, c->body.pos) > 0.35f) {
        steer(s, c, i, t);
        if (ranged(d) && c->mode == CM_ATTACK) c->target_yaw = yaw_to(c->body.pos, s->player.body.pos);
    }
    if (c->anim == ANIM_ATTACK && anim_before < 0.3f && c->anim_time >= 0.3f) land_blow(s, i);
    move(s, c, d, dt, t);
    body_sync(s, i);
}

void creatures_tick(sim *s) {
    const float sun = sun_height(s->time);
    tick_ctx t = { .light = clampf(0.25f + sun * 3, 0.1f, 1), .water = SEA_LEVEL + s->weather.flood,
                   .haze = 1 - 0.6f * clampf(maxf(s->weather.dust, s->weather.snow), 0, 1) - 0.15f * clampf(s->weather.rain, 0, 1),
                   .paths = s->tick % 3 == 0, .picks = 1 };
    t.light = maxf(t.light * (1 - 0.3f * clampf(s->weather.cloud, 0, 1)), 0.1f);
    /* A different one goes first each tick, so the path budget reaches everybody */
    const u32 first = (u32)(s->tick * 7 % MAX_CREATURES);
    for (u32 k = 0; k < MAX_CREATURES; k++) {
        const u32 i = (first + k) % MAX_CREATURES;
        const creature *c = &s->creatures[i];
        if (!c->used) continue;
        if (c->mode == CM_DEAD) { corpse_tick(s, i); continue; }
        if (s->cheats.no_ai) { body_sync(s, i); continue; }
        const float dist = v3_dist(c->body.pos, s->player.body.pos);
        const u32 stride = dist < 55 ? 1 : dist < 100 ? 3 : 8;   /* far ones are updated less often, in larger steps */
        if ((s->tick + i) % stride) continue;
        creature_tick(s, i, (float)stride * SIM_DT, stride == 8, &t);
    }
    if (s->cheats.no_ai) return;
    if (s->tick % SPAWN_TICKS == 0) spawn_ambient(s, &t);
    raid_tick(s, &t);
}
