/* A player: movement, looking at things and using them. Players do not bump into each other: there is no
 * player body in the physics world, so nobody can be boxed in or pushed off a ledge by standing in the way. */
#include "sim/sim.h"

#define RADIUS 0.35f
#define GRAVITY 15.0f
#define JUMP_SPEED 5.75f        /* 1.1 m with this gravity */
#define REACH USE_REACH
#define CLOSE_DISTANCE 5.0f

static const char *const climate_parts[5] = { "climate_part_1", "climate_part_2", "climate_part_3", "climate_part_4", "climate_part_5" };

vec3 player_eye(const sim *s, u32 who) {
    const player *const p = &s->players[who];
    const float h = p->life.dead ? 0.3f : p->life.sleeping ? 0.5f : p->doing == DOING_SIT ? 1.2f : player_rests(p) ? 0.85f : p->crouching ? 1.05f : 1.65f;
    return v3_add(p->body.pos, v3(0, h, 0));
}

/* --- movement --- */

static void move(sim *s, u32 who, const sim_input *in) {
    player *const p = &s->players[who];
    survival *const l = &p->life;
    capsule_state *const b = &p->body;
    /* The input is a direction in the player's own space: forward is -z */
    vec3 wish = v3(clampf(in->move_x, -1, 1), 0, clampf(in->move_z, -1, 1));
    const float length = v3_len(wish);
    if (length > 1) wish = v3_mul(wish, 1 / length);

    if (p->cheats.noclip) {
        const quat turn = quat_mul(quat_yaw(p->yaw), quat_axis(v3(1, 0, 0), p->pitch));
        vec3 dir = quat_rotate(turn, wish);
        dir.y += (float)(in->jump != 0) - (float)(in->crouch != 0);
        b->pos = v3_mad(b->pos, dir, (in->sprint ? 60 : 15) * SIM_DT);
        b->vel = v3(0, 0, 0);
        b->grounded = 0;
        p->fall_speed = 0;
        p->sprinting = p->crouching = p->in_water = 0;
        return;
    }
    wish = yaw_rotate(wish, p->yaw);

    const float level = SEA_LEVEL + s->weather.flood, depth = level - b->pos.y;
    const u8 was_wet = p->in_water;
    p->in_water = depth > 0.7f;
    const int swimming = depth > 1.25f;
    if (p->in_water && !was_wet && b->vel.y < -2) sim_emit_by(s, who, EV_SPLASH, b->pos, 0, 0, -b->vel.y);

    ray_hit hit;
    const int low_roof = p->crouching && phys_raycast(s->phys, v3_add(b->pos, v3(0, 1.0f, 0)), v3(0, 1, 0), 0.85f, BODY_SOLID, PHYS_NONE, &hit);
    p->crouching = (u8)(!swimming && (in->crouch || low_roof));

    const float load = p->carry_max > 0 ? p->carry_weight / p->carry_max : 0;
    float slow = 1 - 0.2f * clampf((load - 0.6f) / 0.4f, 0, 1);
    if (load > 1) slow = clampf(0.55f - (load - 1), 0.12f, 0.55f);
    if (l->fracture) slow *= 0.55f;
    if (l->body_temp < 34) slow *= 0.8f;
    float faster = 0; /* m/s */
    for (int i = 0; i < WEAR_COUNT; i++)
        if (!stack_empty(&p->worn[i])) faster += s->c->items[p->worn[i].item].stats.v[STAT_speed];

    const int moving = v3_dot(wish, wish) > 0.01f;
    p->sprinting = (u8)(in->sprint && moving && !p->crouching && !swimming && load <= 1 && !l->fracture && l->stamina > (p->sprinting ? 0.5f : 12));
    float speed = p->crouching ? 2.0f : p->sprinting ? 6.5f : 4.0f;
    if (swimming) speed = in->sprint && l->stamina > 1 ? 3.0f : 2.0f;
    else if (depth > 0.3f) speed *= 1 - 0.4f * clampf(depth / 1.25f, 0, 1);
    speed = maxf(speed + (swimming || p->crouching ? 0.5f : 1) * faster, 0.5f) * slow;
    if (p->sprinting) l->stamina = maxf(l->stamina - 9 * (1 + maxf(load - 0.5f, 0)) * content_effort(s->c) * SIM_DT, 0);

    const vec3 goal = v3_mul(wish, speed);
    const float grip = 1 - expf(-(swimming ? 4 : b->grounded ? 14 : 2.0f) * SIM_DT);
    b->vel.x += (goal.x - b->vel.x) * grip;
    b->vel.z += (goal.z - b->vel.z) * grip;

    if (swimming) {
        /* Buoyancy holds the eyes above the water. Crouch dives */
        const float lift = in->crouch ? -1.8f : in->jump ? 2.2f : clampf((depth - 1.4f) * 3, -1.5f, 1.5f);
        b->vel.y += (lift - b->vel.y) * (1 - expf(-5 * SIM_DT));
        /* Floating still is a rest, unless the load pulls down */
        const float effort = load > 1 ? 6 : !moving ? -3 : in->sprint && l->stamina > 1 ? 5 : 1.2f;
        l->stamina = clampf(l->stamina - effort * (effort > 0 ? content_effort(s->c) : 1) * SIM_DT, 0, 100);
        if (l->stamina <= 0 && s->tick % (2 * SIM_HZ) == 0) player_hurt(s, who, 5, b->pos, HARM_DROWN);
        p->fall_speed = 0;
    } else {
        b->vel.y -= GRAVITY * SIM_DT;
        const float leap = 6 * content_effort(s->c);
        if (in->jump && b->grounded && !p->crouching && l->stamina >= leap && load <= 1.2f) {
            b->vel.y = JUMP_SPEED * (l->fracture ? 0.6f : 1);
            b->grounded = 0;
            l->stamina -= leap;
            sim_emit_by(s, who, EV_JUMP, b->pos, 0, 0, 0);
        }
        b->vel.y = maxf(b->vel.y, -55);
    }

    const vec3 before = b->pos;
    const u8 was_grounded = b->grounded;
    const float falling = -b->vel.y;
    if (!was_grounded) p->fall_speed = maxf(p->fall_speed, falling);
    phys_capsule_move(s->phys, b, RADIUS, p->crouching ? 1.2f : 1.8f, 0.45f, SIM_DT, BODY_SOLID, PHYS_NONE);
    b->pos.x = clampf(b->pos.x, -WORLD_HALF + 4, WORLD_HALF - 4);
    b->pos.z = clampf(b->pos.z, -WORLD_HALF + 4, WORLD_HALF - 4);
    const float floor_y = terrain_height(s->ground, b->pos.x, b->pos.z);
    if (b->pos.y < floor_y - 0.5f) { b->pos.y = floor_y; b->vel.y = 0; b->grounded = 1; }

    if (b->grounded) {
        const float v = p->fall_speed;
        if (!was_grounded && v > 3) sim_emit_by(s, who, EV_LAND, b->pos, 0, (u16)terrain_ground(s->ground, b->pos.x, b->pos.z), v);
        if (v > 11 && depth < 0.7f) { /* a little over 4 m */
            if (v > 14 && rng_f(&s->rng) < (v - 13) * 0.2f && !p->cheats.god) { l->fracture = 1; sim_message(s, who, "You broke a leg"); }
            player_hurt(s, who, (v - 11) * 9, b->pos, HARM_FALL);
        }
        p->fall_speed = 0;
        const float walked = sqrtf((b->pos.x - before.x) * (b->pos.x - before.x) + (b->pos.z - before.z) * (b->pos.z - before.z));
        if (walked > 1e-4f && walked < 1) {
            const float stride = p->sprinting ? 2.6f : p->crouching ? 1.3f : 1.8f, old = p->stats.distance;
            p->stats.distance += walked;
            if (floorf(old / stride) != floorf(p->stats.distance / stride)) {
                const float loud = p->sprinting ? 16 : p->crouching ? 2 : 7;
                sim_emit_by(s, who, EV_FOOTSTEP, b->pos, b->ground_body, (u16)terrain_ground(s->ground, b->pos.x, b->pos.z), loud);
                noise_at(s, b->pos, loud);
            }
        }
    }
}

/* --- what the player looks at --- */

static float ray_sphere(vec3 o, vec3 d, vec3 center, float radius) {
    const vec3 m = v3_sub(center, o);
    const float along = v3_dot(m, d), off2 = v3_dot(m, m) - along * along;
    return along < 0 || off2 > radius * radius ? -1 : maxf(along - sqrtf(radius * radius - off2), 0);
}

/* Small things on the ground need no exact aim: the one nearest to the line of sight counts, else one at the feet.
 * Only when nothing else is under the crosshair, and only what the eye can see */
#define AIM_SLACK 0.9f
#define FEET_REACH 1.3f
static void aim_near(sim *s, u32 who, vec3 eye, vec3 dir, sim_target *t) {
    const player *const p = &s->players[who];
    if (p->life.dead || (t->kind != BODY_NONE && t->kind != BODY_TERRAIN && t->kind != BODY_PROP)) return;
    if (dir.y < -0.1f && (SEA_LEVEL + s->weather.flood - eye.y) / dir.y < t->distance) return;       /* looks at water: that is for drinking */
    const float lift = 0.15f;
    sim_target best = { .kind = BODY_NONE };
    float least = 1e9f;
    u32 bodies[64];
    u16 list[256];
    const int nodes = phys_sphere(s->phys, eye, REACH + 0.3f, BODY_BIT(BODY_NODE), bodies, COUNT(bodies));
    const int drops = near_drops(s, eye, REACH + 0.3f, list, COUNT(list)), all = drops < 0 ? s->drop_top : drops;
    for (int i = 0; i < nodes + all; i++) {
        const u32 drop_at = i < nodes ? 0 : drops < 0 ? (u32)(i - nodes) : list[i - nodes];
        const phys_body *const b = i < nodes ? phys_get(s->phys, bodies[i]) : 0;
        if (i < nodes ? !b || b->box_count || !s->c->nodes[s->layout->nodes[b->owner].type].pickup : !s->drops[drop_at].used) continue;
        const vec3 at = v3_add(b ? b->pos : s->drops[drop_at].pos, v3(0, lift, 0)), to = v3_sub(at, eye);
        const float far_ = v3_len(to);
        if (far_ > REACH || far_ < 0.01f) continue;
        const float off = v3_len(v3_sub(to, v3_mul(dir, clampf(v3_dot(to, dir), 0, t->distance))));
        const float feet = v3_dist(at, p->body.pos);
        const float score = off < AIM_SLACK ? off : feet < FEET_REACH ? AIM_SLACK + feet : 1e9f;
        if (score >= least) continue;
        ray_hit wall;
        const vec3 way = v3_mul(to, 1 / far_);
        if (phys_raycast(s->phys, eye, way, far_ - 0.3f, BODY_SOLID, PHYS_NONE, &wall)) continue;
        least = score;
        best = (sim_target){ b ? BODY_NODE : BODY_DROP, b ? b->owner : drop_at, at, v3_mul(way, -1), far_ };
    }
    if (best.kind != BODY_NONE) *t = best;
}

/* Where a dead one lies, as a row of balls half in the ground from its feet to its head: i of them, returns how many. What
 * goes on two legs falls over on its feet: two of the four deaths on the back, the others where it stood (person.c picks
 * them by the same number). An animal drops on its side around its middle */
static int lying(const sim *s, u32 index, int i, vec3 *at, float *r) {
    const creature *const c = &s->creatures[index];
    const creature_def *const d = &s->c->creatures[c->def];
    const int upright = !d->flying && d->height > 2.5f * maxf(d->length, d->radius), back = !(index & 1);
    const float length = maxf(d->length, d->radius), from = !upright ? -length : back ? -0.2f * d->height : -0.45f * d->height, to = !upright ? 0.85f * length : back ? 0.95f * d->height : 0.5f * d->height;
    *r = upright ? 0.35f : maxf(maxf(0.3f, d->radius * 0.7f), d->height * 0.3f);
    const int n = 1 + (int)ceilf((to - from) / *r);
    *at = v3_add(c->body.pos, yaw_rotate(v3(0, 0, lerpf(from, to, (float)i / (float)(n - 1))), c->yaw));
    /* Along a slope, but flat on a floor */
    if (fabsf(terrain_height(s->ground, c->body.pos.x, c->body.pos.z) - at->y) < 0.3f) at->y = clampf(terrain_height(s->ground, at->x, at->z), at->y - 1.5f, at->y + 1.5f);
    at->y += 0.12f;
    return n;
}

static void find_target(sim *s, u32 who) {
    const vec3 eye = player_eye(s, who), dir = look_dir(s->players[who].yaw, s->players[who].pitch);
    sim_target t = { .kind = BODY_NONE, .index = NONE32, .pos = v3_mad(eye, dir, REACH), .normal = v3_mul(dir, -1), .distance = REACH };
    ray_hit hit;
    const int seen = phys_raycast(s->phys, eye, dir, AIM_REACH, BODY_SOLID, PHYS_NONE, &hit);
    if (seen && hit.t <= REACH) t = (sim_target){ hit.kind, hit.owner, hit.pos, hit.normal, hit.t };
    /* Only what is around: the lists come in rising order, so of two things at the same distance the first slot wins as ever */
    u16 list[256];
    const int creatures = near_creatures(s, eye, REACH + 4, list, COUNT(list));
    for (u32 n = 0; n < (creatures < 0 ? (u32)s->creature_top : (u32)creatures); n++) {
        const u32 i = creatures < 0 ? n : list[n];
        const creature *const c = &s->creatures[i];
        if (!c->used || v3_dist(c->body.pos, eye) > REACH + 4) continue;
        const creature_def *const d = &s->c->creatures[c->def];
        /* Two spheres are close enough for a prompt while it stands */
        const int dead = c->mode == CM_DEAD;
        float r = maxf(d->radius, d->height * 0.3f);
        for (int k = 0, count = 2; k < count; k++) {
            vec3 ball = v3_add(c->body.pos, v3(0, d->height * (k ? 0.75f : 0.3f), 0));
            if (dead) count = lying(s, i, k, &ball, &r);
            const float at = ray_sphere(eye, dir, ball, r);
            if (at >= 0 && at < t.distance) t = (sim_target){ BODY_CREATURE, i, v3_mad(eye, dir, at), v3_mul(dir, -1), at };
        }
    }
    float at_plant;
    const int plant = node_soft_hit(s, eye, dir, t.distance, &at_plant);
    if (plant >= 0) t = (sim_target){ BODY_NODE, (u32)plant, v3_mad(eye, dir, at_plant), v3_mul(dir, -1), at_plant };
    /* Drops are small and lie on things, so they win over what is just behind them */
    float best = t.distance + 0.15f;
    const int drops = near_drops(s, eye, REACH + 0.5f, list, COUNT(list));
    for (u32 n = 0; n < (drops < 0 ? (u32)s->drop_top : (u32)drops); n++) {
        const u32 i = drops < 0 ? n : list[n];
        const drop *const d = &s->drops[i];
        if (!d->used) continue;
        const float at = ray_sphere(eye, dir, v3_add(d->pos, v3(0, 0.1f, 0)), 0.25f);
        if (at >= 0 && at <= REACH && at < best) { best = at; t = (sim_target){ BODY_DROP, i, d->pos, v3_mul(dir, -1), at }; }
    }
    aim_near(s, who, eye, dir, &t);
    if (t.kind == BODY_NONE && seen && hit.kind == BODY_PIECE) t = (sim_target){ hit.kind, hit.owner, hit.pos, hit.normal, hit.t };
    s->players[who].target = t;
}

/* --- using things --- */

static int near_player(const sim *s, u32 who, vec3 pos) { return v3_dist(pos, v3_add(s->players[who].body.pos, v3(0, 1, 0))) < CLOSE_DISTANCE; }

static int find_item(const content *c, const char *id) {
    for (int i = 0; i < c->item_count; i++)
        if (!strcmp(c->items[i].id, id)) return i;
    return -1;
}

/* One station for all: whoever brings the part moves everybody a step on. */
static void repair_core(sim *s, u32 who, const piece *at) {
    const poi *const station = &s->layout->pois[1];
    if (s->layout->poi_count < 2 || v3_dist(at->pos, station->pos) > maxf(station->radius, 30)) { sim_message(s, who, "Only the core of the climate station can be repaired"); return; }
    if (s->climate_stage >= 5) { sim_message(s, who, "The climate station is running"); return; }
    const int part = find_item(s->c, climate_parts[s->climate_stage]);
    if (part < 0 || !slots_take(s->players[who].bag, BAG_SLOTS, part, 1)) {
        sim_message(s, who, "The core needs: %s", part < 0 ? climate_parts[s->climate_stage] : s->c->items[part].name);
        return;
    }
    /* Who brought it is kept with the name they had then: the record may be gone when the station runs */
    const u32 by = person_of(s, who);
    s->climate_by[s->climate_stage].person = by < MAX_PEOPLE ? (u16)(by + 1) : 0;
    s->climate_by[s->climate_stage].tick = s->tick;
    memcpy(s->climate_by[s->climate_stage].name, by < MAX_PEOPLE ? s->people[by].name : "", NAME_SIZE);
    s->climate_stage++;
    sim_emit_by(s, who, EV_OBJECTIVE, at->pos, s->climate_stage, (u16)part, (float)s->climate_stage)->to = TO_ALL;
    sim_message(s, who, "Climate station repaired: %d of 5", s->climate_stage);
    if (s->climate_stage == 5) sim_emit_by(s, who, EV_GAME_WON, at->pos, 0, 0, 1)->to = TO_ALL;
}

static int is_day(const sim *s) { const float day = day_fraction(s->time); return day > 0.27f && day < 0.72f; }

/* Alone, sleep skips the night. With others in the world the night stays as long as it is and sleep is a rest:
 * survival.c lets the body mend faster. */
static void go_to_sleep(sim *s, u32 who) {
    player *const p = &s->players[who];
    if (p->bed_piece >= MAX_PIECES || !s->pieces[p->bed_piece].used || !near_player(s, who, s->pieces[p->bed_piece].pos)) { sim_message(s, who, "You need a bed"); return; }
    if (is_day(s)) { sim_message(s, who, "You can only sleep at night"); return; }
    const char *const danger = danger_near(s, who);
    if (danger) { sim_message(s, who, "You can't sleep: %s nearby", danger); return; }
    const char *const cold = p->cheats.god ? 0 : cold_bed(s, who, s->pieces[p->bed_piece].pos);
    if (cold) { sim_message(s, who, "%s", cold); return; }
    if (p->life.body_temp > 38.8f) { sim_message(s, who, "You are too hot to sleep"); return; }
    if (p->life.food <= 1 || p->life.water <= 1) { sim_message(s, who, p->life.water > 1 ? "You are too hungry to sleep" : "You are too thirsty to sleep"); return; }
    p->life.sleeping = 1;
    p->open_container = p->open_device = NONE32;
    player_lie(s, who);
}

/* Doors, water and devices belong to build.c. The core and sleeping are ours. */
static void use_piece(sim *s, u32 who, u32 index, int trusted) {
    if (index >= (u32)s->piece_top || !s->pieces[index].used || s->pieces[index].def >= s->c->piece_count || !near_player(s, who, s->pieces[index].pos)) return;
    const u8 kind = s->c->pieces[s->pieces[index].def].device;
    if (piece_is_seat(s->c, s->pieces[index].def) && (trusted || sim_may(s, who, index, RIGHT_USE))) { player_sit(s, who, index); return; }
    if (kind == DEVICE_CLIMATE_CORE) { repair_core(s, who, &s->pieces[index]); return; }
    build_command(s, who, &(sim_cmd){ .kind = CMD_USE_PIECE, .who = (u8)who, .trusted = (u8)trusted, .a = index });
    if (kind == DEVICE_BED && !is_day(s) && s->players[who].bed_piece == index) go_to_sleep(s, who);
}

/* The content depends on the secret and the place only, not on when it is opened or by whom. The map seed is known
 * to every client, so it must not be what decides here: nobody shall know what is in a crate before opening it. */
static void fill_loot(sim *s, u32 index) {
    container *const crate = &s->containers[index];
    if (crate->looted || crate->kind != 1 || index >= (u32)s->layout->loot_count) return;
    crate->looted = 1;
    const u16 table = s->layout->loot[index].table;
    if (table >= s->c->loot_count) return;
    const loot_def *const d = &s->c->loot[table];
    rng r = rng_seed(s->secret ^ (0x9e3779b97f4a7c15ull * (index + 1)));
    float total = 0;
    for (int i = 0; i < d->entry_count && i < 16; i++) total += d->entries[i].weight;
    const int rolls = d->rolls_min + (int)rng_below(&r, (u32)maxi(d->rolls_max - d->rolls_min, 0) + 1);
    for (int k = 0; k < rolls && total > 0; k++) {
        float x = rng_f(&r) * total;
        int e = 0;
        while (e < d->entry_count - 1 && (x -= d->entries[e].weight) >= 0) e++;
        const loot_entry *const le = &d->entries[e];
        if (le->item >= s->c->item_count) continue;
        const int stacks = s->c->items[le->item].stack_max > 1;
        item_stack st = stack_make(s->c, le->item, le->min + (int)rng_below(&r, (u32)maxi(le->max - le->min, 0) + 1), stacks ? 50 : 20 + (int)rng_below(&r, 61));
        if (!stacks && st.durability) st.durability = (u16)maxi(1, (int)(st.durability * rng_range(&r, 0.3f, 1)));
        slots_add(s->c, crate->slot, crate->slots, &st);
    }
}

/* Of a pile as much as one can carry, and one more whatever it weighs: wood is fetched load by load, and a single heavy
 * thing can always be taken */
static void take_drop(sim *s, u32 who, u32 index) {
    if (index >= MAX_DROPS || !s->drops[index].used) return;
    drop *const d = &s->drops[index];
    player *const p = &s->players[who];
    const int before = d->stack.count, item = d->stack.item;
    item_stats of;
    stack_stats(s->c, &d->stack, &of);
    const float each = of.v[STAT_weight];
    item_stack load = d->stack;
    if (each > 0) load.count = (u16)clampi((int)((p->carry_max - p->carry_weight) / each + 1e-3f), 1, before);
    const int most = load.count;
    slots_add(s->c, p->bag, BAG_SLOTS, &load);
    const int taken = most - load.count;
    d->stack.count = (u16)(before - taken);
    p->carry_weight += each * (float)taken;                 /* added up once a tick: the next pile comes before that */
    if (taken) { sim_emit_to(s, who, EV_PICKUP, d->pos, (u32)item, (u16)item, (float)taken); player_do(s, who, DOING_PICKUP, 0, doing_seconds[DOING_PICKUP]); }
    else sim_message(s, who, "Your bag is full");
    if (taken && taken == most && most < before) sim_message(s, who, "You carry all you can. The rest stays here");
    if (stack_empty(&d->stack)) { *d = (drop){ .stack = EMPTY_STACK }; s->drop_free = mini(s->drop_free, (int)index); }
}

water_kind water_ahead(const sim *s, u32 who, vec3 *at) {
    const player *const p = &s->players[who];
    const vec3 eye = player_eye(s, who), dir = look_dir(p->yaw, p->pitch);
    const float level = SEA_LEVEL + s->weather.flood;
    const float reach = dir.y < -0.1f ? (level - eye.y) / dir.y : -1;
    vec3 on = v3_mad(eye, dir, reach);
    if (reach < 0 || reach > REACH || reach > p->target.distance) {
        if (!p->in_water) return WATER_NONE;
        on = v3(p->body.pos.x, level, p->body.pos.z);
    }
    if (at) *at = on;
    return terrain_biome(s->ground, on.x, on.z) == BIOME_COAST ? WATER_SALT : WATER_FRESH;
}

int vessel_room(const sim *s, u32 who) {
    const player *const p = &s->players[who];
    const item_stack *const held = &p->bag[p->hotbar];
    const u16 fills = stack_empty(held) || !s->c->items[held->item].holds ? NONE16 : s->c->items[held->item].fills;
    if (fills == NONE16) return -1;
    int left = -slots_count(p->bag, BAG_SLOTS, fills);
    for (int i = 0; i < BAG_SLOTS; i++) if (!stack_empty(&p->bag[i]) && s->c->items[p->bag[i].item].fills == fills) left += s->c->items[p->bag[i].item].holds * p->bag[i].count;
    return maxi(left, 0);
}

/* Open water saves a life now and costs some health later. With a vessel in the hand it is taken along. */
static void drink_raw(sim *s, u32 who) {
    player *const p = &s->players[who];
    survival *const l = &p->life;
    vec3 at;
    const water_kind water = water_ahead(s, who, &at);
    if (water == WATER_NONE) return;
    if (water == WATER_SALT) { sim_message(s, who, "Salt water"); return; }
    const int left = vessel_room(s, who);
    if (left == 0) { sim_message(s, who, "It is full"); return; }
    if (left > 0) {
        player_give(s, who, stack_make(s->c, s->c->items[p->bag[p->hotbar].item].fills, left, 50));
        sim_emit_by(s, who, EV_DRINK, at, NONE32, NONE16, 0.3f);
        return;
    }
    if (l->water > 95) { sim_message(s, who, "You are not thirsty"); return; }
    l->water = minf(l->water + 15, 100);
    l->body_temp -= clampf(l->body_temp - 37, 0, DRINK_COOLS * 15);
    l->toxicity = minf(l->toxicity + 5, 100);
    if (rng_f(&s->rng) < 0.3f) l->infection = minf(l->infection + 8, 100);
    sim_emit_by(s, who, EV_DRINK, at, NONE32, NONE16, 0.3f);
    player_do(s, who, DOING_DRINK, 0, doing_seconds[DOING_DRINK]);
}

/* What a dead player left behind is theirs to fetch, unless players may fight each other anyway. */
static int may_open(sim *s, u32 who, u32 index) {
    const container *const c = &s->containers[index];
    if (c->kind != 2 || c->owner != NONE32 || c->player >= MAX_PEOPLE || !s->people[c->player].used || c->player == person_of(s, who) || s->rules.pvp) return 1;
    sim_message(s, who, "This is not yours");
    return 0;
}

static void interact(sim *s, u32 who) {
    player *const p = &s->players[who];
    const sim_target t = p->target;
    switch (t.kind) {
    case BODY_DROP: take_drop(s, who, t.index); return;
    case BODY_NODE: node_pick(s, who, t.index); return;
    case BODY_PIECE: if (target_far(&t)) break; use_piece(s, who, t.index, 0); return;
    case BODY_LOOT:
        if (t.index >= MAX_CONTAINERS || !s->containers[t.index].used || !may_open(s, who, t.index)) return;
        fill_loot(s, t.index);
        p->open_container = t.index;
        p->open_device = NONE32;
        return;
    case BODY_CREATURE: /* the pockets of a dead one */
        for (int i = s->layout->loot_count; i < s->container_top; i++) {
            const container *const c = &s->containers[i];
            if (!c->used || c->kind != 2 || c->owner != t.index) continue;
            p->open_container = (u32)i;
            p->open_device = NONE32;
            return;
        }
        break;
    default: break;
    }
    /* Nothing in the way: take what lies around */
    int nearest = -1;
    float best = 1.6f;
    for (int i = 0; i < s->drop_top; i++) {
        if (!s->drops[i].used) continue;
        const float r = v3_dist(s->drops[i].pos, p->body.pos);
        if (r < best) { best = r; nearest = i; }
    }
    if (nearest >= 0) take_drop(s, who, (u32)nearest);
    else drink_raw(s, who);
}

void player_command(sim *s, u32 who, const sim_cmd *cmd) {
    switch (cmd->kind) {
    case CMD_INTERACT: interact(s, who); break;
    case CMD_USE_PIECE: use_piece(s, who, cmd->a, cmd->trusted); break;
    case CMD_CLOSE: station_left(s, who); s->players[who].open_container = s->players[who].open_device = NONE32; break;
    case CMD_SLEEP: go_to_sleep(s, who); break;
    case CMD_EMOTE: player_emote(s, who, cmd->a); break;
    default: break;
    }
}

/* Whatever is open closes when its owner is gone or out of reach. */
static void check_open(sim *s, u32 who) {
    player *const p = &s->players[who];
    if (p->open_device != NONE32) {
        const device *const d = p->open_device < MAX_DEVICES ? &s->devices[p->open_device] : 0;
        int shut = !d || !d->used || d->piece >= MAX_PIECES || !s->pieces[d->piece].used || !near_player(s, who, s->pieces[d->piece].pos);
        /* A lock was set, a crew parted, somebody else's work went in: the panel shuts in front of them */
        if (!shut) shut = !sim_may_open(s, who, p->open_device);
        if (shut) { station_left(s, who); p->open_device = p->open_container = NONE32; }
    }
    if (p->open_container == NONE32) return;
    const container *const c = p->open_container < MAX_CONTAINERS ? &s->containers[p->open_container] : 0;
    int ok = c && c->used;
    if (ok && c->kind == 1) ok = p->open_container < (u32)s->layout->loot_count && near_player(s, who, s->layout->loot[p->open_container].pos);
    if (ok && c->kind == 2) ok = near_player(s, who, c->owner < MAX_CREATURES ? s->creatures[c->owner].body.pos : c->pos);
    if (!ok) p->open_container = NONE32;
}

void player_tick(sim *s, u32 who, const sim_input *in) {
    player *const p = &s->players[who];
    if (isfinite(in->yaw)) p->yaw = remainderf(in->yaw, 2 * PI_F);
    if (isfinite(in->pitch)) p->pitch = clampf(in->pitch, -1.55f, 1.55f);
    sim_input use = *in;
    if (!isfinite(use.move_x)) use.move_x = 0;
    if (!isfinite(use.move_z)) use.move_z = 0;
    if (p->life.sleeping && (use.jump || fabsf(use.move_x) + fabsf(use.move_z) > 0.5f)) p->life.sleeping = 0;
    doing_tick(s, who, &use);
    if (p->life.dead || p->life.sleeping) {
        p->body.vel = v3(0, 0, 0);
        p->sprinting = 0;
        p->target = (sim_target){ .kind = BODY_NONE, .index = NONE32, .pos = p->body.pos, .normal = v3(0, 1, 0) };
        return;
    }
    if (p->doing == DOING_SIT) { p->body.vel = v3(0, 0, 0); p->sprinting = p->crouching = 0; }
    else {
        if (player_rests(p)) use = (sim_input){ .yaw = use.yaw, .pitch = use.pitch };
        move(s, who, &use);
    }
    check_open(s, who);
    find_target(s, who);
}
