/* The body: hunger, thirst, temperature, poison, radiation, wounds, sleep, death. */
#include "sim/sim.h"

#define FOOD_PER_S (100 / (2 * DAY_SECONDS))   /* a full bar lasts two idle days, water one */
#define WATER_PER_S (100 / DAY_SECONDS)
#define FIRE_REACH 5.0f

typedef struct gear { float armor, cold, heat, water, dust, toxin, radiation; } gear; /* cold and heat in degrees, the rest in 0..1 */

static void wear_down(sim *s, item_stack *st, int points) {
    if (stack_empty(st) || !st->durability || points <= 0) return;
    if (st->durability > points) { st->durability = (u16)(st->durability - points); return; }
    st->durability = 0;
    sim_emit(s, EV_ITEM_BROKE, s->player.body.pos, st->item, st->item, 0);
}

/* Percentages add up. Broken gear only keeps a fifth of its warmth and nothing else. */
static gear worn_gear(const sim *s) {
    gear g = { 0 };
    for (int i = 0; i < WEAR_COUNT; i++) {
        const item_stack *const st = &s->player.worn[i];
        if (stack_empty(st)) continue;
        item_stats v;
        stack_stats(s->c, st, &v);
        const float ok = v.v[STAT_durability] > 0 && !st->durability ? 0 : 1;
        g.armor += v.v[STAT_armor] * ok;
        g.cold += v.v[STAT_cold] * maxf(ok, 0.2f);
        g.heat += v.v[STAT_heat] * maxf(ok, 0.2f);
        g.water += v.v[STAT_water] * ok;
        g.dust += v.v[STAT_dust] * ok;
        g.toxin += v.v[STAT_toxin] * ok;
        g.radiation += v.v[STAT_radiation] * ok;
    }
    g.armor = clampf(g.armor * 0.01f, 0, 0.85f);
    g.water = clampf(g.water * 0.01f, 0, 1);
    g.dust = clampf(g.dust * 0.01f, 0, 1);
    g.toxin = clampf(g.toxin * 0.01f, 0, 1);
    g.radiation = clampf(g.radiation * 0.01f, 0, 0.98f);
    return g;
}

/* --- death --- */

static int corpse_new(sim *s, vec3 pos) {
    static const box corpse_box = { { 0, 0.2f, 0 }, { 0.45f, 0.2f, 0.3f } };
    for (int i = s->layout->loot_count; i < MAX_CONTAINERS; i++) {
        container *const c = &s->containers[i];
        if (c->used) continue;
        *c = (container){ .used = 1, .slots = CONTAINER_SLOTS, .looted = 1, .kind = 2, .owner = NONE32, .pos = pos };
        for (int k = 0; k < CONTAINER_SLOTS; k++) c->slot[k] = EMPTY_STACK;
        c->body = phys_add(s->phys, BODY_LOOT, (u32)i, pos, 0, 1, &corpse_box, 1);
        s->container_top = maxi(s->container_top, i + 1);
        return i;
    }
    return -1;
}

void player_drop_corpse(sim *s) {
    player *const p = &s->player;
    int crate = -1, made = 0;
    /* The bag, what is worn, then what was being worked on */
    for (int i = 0; i < BAG_SLOTS + WEAR_COUNT + QUEUE_LEN * 6; i++) {
        const int q = i - BAG_SLOTS - WEAR_COUNT;
        item_stack *const st = i < BAG_SLOTS ? &p->bag[i] : q < 0 ? &p->worn[i - BAG_SLOTS] : &p->craft[q / 6].inputs[q % 6];
        while (!stack_empty(st)) {
            if (crate >= 0 && !slots_add(s->c, s->containers[crate].slot, CONTAINER_SLOTS, st)) break;
            crate = corpse_new(s, v3_add(p->body.pos, v3(0.9f * (float)made++, 0, 0)));
            if (crate < 0) { drop_spawn(s, *st, v3_add(p->body.pos, v3(0, 0.5f, 0)), v3(0, 0, 0)); *st = EMPTY_STACK; }
        }
        *st = EMPTY_STACK;
    }
    for (int i = 0; i < QUEUE_LEN; i++) { p->craft[i].count = p->craft[i].recipe = 0; p->craft[i].progress = 0; }
}

static void die_now(sim *s) {
    survival *const l = &s->player.life;
    if (l->dead) return;
    l->health = 0;
    l->dead = 1;
    l->sleeping = 0;
    s->open_container = s->open_device = NONE32;
    s->stats.deaths++;
    sim_emit(s, EV_PLAYER_DIED, s->player.body.pos, 0, 0, 0);
    player_drop_corpse(s);
}

static void drain(sim *s, float points) {
    if (s->cheats.god || s->player.life.dead || points <= 0) return;
    s->player.life.health -= points;
    if (s->player.life.health <= 0) die_now(s);
}

void player_hurt(sim *s, float points, vec3 from) {
    if (s->cheats.god || s->player.life.dead || !(points > 0)) return;
    s->player.life.sleeping = 0;
    sim_event *const e = sim_emit(s, EV_PLAYER_HURT, s->player.body.pos, 0, 0, points);
    e->pos2 = from;
    drain(s, points);
}

void player_damage(sim *s, float points, damage_type type, vec3 from) {
    if (s->cheats.god || s->player.life.dead || !(points > 0)) return;
    const gear g = worn_gear(s);
    static const float effect[DMG_COUNT] = { [DMG_BLUNT] = 0.8f, [DMG_SLASH] = 1, [DMG_PIERCE] = 0.9f, [DMG_BULLET] = 0.75f,
                                             [DMG_ENERGY] = 0.6f, [DMG_FIRE] = 0.4f, [DMG_SHOCK] = 0.4f, [DMG_EXPLOSIVE] = 0.7f };
    float armor = g.armor * (type < DMG_COUNT ? effect[type] : 1);
    if (type == DMG_FIRE) armor += 0.01f * maxf(g.heat, 0);
    const float through = points * (1 - clampf(armor, 0, 0.85f));
    for (int i = 0; i < WEAR_COUNT; i++) {
        item_stack *const st = &s->player.worn[i];
        if (!stack_empty(st) && s->c->items[st->item].stats.v[STAT_armor] > 0) wear_down(s, st, 1 + (int)(points * 0.1f));
    }
    skill_gain(s, SKILL_COMBAT, 0.05f);
    player_hurt(s, through, from);
}

void player_respawn(sim *s) {
    player *const p = &s->player;
    if (!p->life.dead) return;
    vec3 at = p->spawn;
    if (p->bed_piece < MAX_PIECES && s->pieces[p->bed_piece].used && s->pieces[p->bed_piece].def < s->c->piece_count &&
        s->c->pieces[s->pieces[p->bed_piece].def].device == DEVICE_BED) {
        at = v3_add(s->pieces[p->bed_piece].pos, v3(0, 0.6f, 0));
    } else if (p->bed_piece != NONE32) {
        p->bed_piece = NONE32;
        sim_message(s, "Your bed is gone");
    }
    p->body = (capsule_state){ .pos = at, .ground_normal = { 0, 1, 0 }, .ground_body = PHYS_NONE };
    p->fall_speed = p->reload = p->draw = p->swing = 0;
    p->life = (survival){ .health = 60, .stamina = 100, .food = 50, .water = 50, .body_temp = 37 };
}

/* --- eating and medicine --- */

int consume_item(sim *s, u32 slot) {
    item_stack *const st = slot_ptr(s, slot);
    if (!st || stack_empty(st) || s->player.life.dead) return 0;
    const item_def *const d = &s->c->items[st->item];
    survival *const l = &s->player.life;
    const int eats = d->food > 0, drinks = d->drink > 0;
    const int heals = d->heal != 0 || d->cure_toxin > 0 || d->cure_radiation > 0 || d->cure_infection > 0 || d->stop_bleeding > 0 || d->splint > 0;
    if (!eats && !drinks && !heals && d->stamina <= 0 && d->warmth == 0) return 0;
    if (eats && !drinks && !heals && l->food > 99) { sim_message(s, "You are full"); return 0; }
    if (drinks && !eats && !heals && l->water > 99) { sim_message(s, "You are not thirsty"); return 0; }
    const float q = 0.8f + 0.004f * st->quality;
    const int stale = d->spoil_hours > 0 && st->durability < 250;
    l->food = clampf(l->food + d->food * q, 0, 100);
    l->water = clampf(l->water + d->drink, 0, 100);
    l->stamina = clampf(l->stamina + d->stamina * q, 0, 100);
    /* Hot food helps the cold, a cold drink the overheated */
    if (d->warmth > 0) l->body_temp += minf(d->warmth, maxf(37 - l->body_temp, 0));
    else l->body_temp += maxf(d->warmth, minf(37 - l->body_temp, 0));
    l->toxicity = clampf(l->toxicity - d->cure_toxin * q, 0, 100);
    l->radiation = clampf(l->radiation - d->cure_radiation * q, 0, 100);
    l->infection = clampf(l->infection - d->cure_infection * q, 0, 100);
    l->bleeding = clampf(l->bleeding - d->stop_bleeding * q, 0, 100);
    if (d->splint > 0) l->fracture = 0;
    if (stale && rng_f(&s->rng) < 0.3f) l->infection = clampf(l->infection + 15, 0, 100);
    sim_emit(s, eats ? EV_EAT : drinks ? EV_DRINK : EV_HEAL, s->player.body.pos, st->item, st->item, 0);
    const float heal = d->heal;
    st->count--;
    if (!st->count) *st = EMPTY_STACK;
    if (heal > 0) l->health = clampf(l->health + heal * q, 0, 100);
    else if (heal < 0) player_hurt(s, -heal, s->player.body.pos); /* may die, so nothing touches the slot after this */
    return 1;
}

/* --- every tick --- */

static float fire_warmth(const sim *s, vec3 pos) {
    float best = 0;
    for (int i = 0; i < s->device_top; i++) {
        const device *const d = &s->devices[i];
        if (!d->used || d->temperature < 60 || d->piece >= MAX_PIECES) continue;
        const float r = v3_dist(s->pieces[d->piece].pos, pos);
        if (r < FIRE_REACH) best = maxf(best, 24 * (1 - r / FIRE_REACH) * clampf(d->temperature / 300, 0, 1));
    }
    return best;
}

/* Clothes shift the range the body can hold by itself. Body temperature drifts to a balance outside of it. */
static void temperature_tick(sim *s, const gear *g, const room *r, float dt) {
    player *const p = &s->player;
    survival *const l = &p->life;
    const vec3 pos = p->body.pos;
    float air = air_temperature(&s->weather, terrain_biome(s->ground, pos.x, pos.z), s->time, pos.y);
    const int closed = r && (r->airtight || r->heated);
    if (closed) air = r->temperature;
    const float fire = fire_warmth(s, pos);
    air += closed ? fire * 0.4f : fire;
    l->air_temp = air;

    float wet = -0.35f - 0.02f * maxf(air - 10, 0) - 0.08f * fire;
    if (p->in_water) wet = 40;
    else if (!l->sheltered && s->weather.rain > 0) wet = 1.5f * s->weather.rain * (1 - g->water);
    l->wetness = clampf(l->wetness + wet * dt, 0, 100);

    float feel = air - 0.1f * l->wetness;
    if (!l->sheltered && !closed && air < 20) feel -= 0.3f * s->weather.wind;
    const float effort = p->sprinting ? 4 : 0;
    const float low = 15 - effort - g->cold, high = 33 - effort + g->heat - 0.2f * g->cold;
    float balance = 37;
    if (feel < low) balance -= 0.28f * (low - feel);
    else if (feel > high) balance += 0.2f * (feel - high);
    if (l->infection > 40) balance += 0.02f * (l->infection - 40);
    /* Warming up is much quicker than cooling down */
    const int away = fabsf(balance - 37) > fabsf(l->body_temp - 37);
    l->body_temp += (balance - l->body_temp) * (1 - expf(-dt / (away ? 300.0f : 70.0f)));
    l->body_temp = clampf(l->body_temp, 25, 43);
    if (l->body_temp < 35) drain(s, 0.06f * (35 - l->body_temp) * dt);
    if (l->body_temp > 39) drain(s, 0.12f * (l->body_temp - 39) * dt);
}

static void poison_tick(sim *s, const gear *g, const room *r, float dt) {
    player *const p = &s->player;
    survival *const l = &p->life;
    const vec3 pos = p->body.pos;
    const biome b = terrain_biome(s->ground, pos.x, pos.z);
    const float open = r && r->airtight ? 1 - clampf(r->clean, 0, 1) : 1;
    const float toxin = biome_toxicity(&s->weather, b, pos.y) * open;
    const float dust = l->sheltered ? 0 : s->weather.dust * 0.5f * open;
    const float exposure = toxin * (1 - g->toxin) + dust * (1 - g->dust);
    /* The body copes with a little all the time, so mild places are liveable */
    l->toxicity = clampf(l->toxicity + (exposure * 0.6f - 0.06f - 0.001f * l->toxicity) * dt, 0, 100);
    if (l->toxicity > 50) drain(s, 0.012f * (l->toxicity - 50) * dt);

    /* Filters clog with what they stop */
    item_stack *const mask = &p->worn[WEAR_FACE];
    if (!stack_empty(mask) && mask->durability) {
        const item_stats *const v = &s->c->items[mask->item].stats;
        const float load = (v->v[STAT_toxin] > 0 ? toxin : 0) + (v->v[STAT_dust] > 0 ? dust : 0);
        if (load > 0.01f && rng_f(&s->rng) < load * 0.5f * dt) wear_down(s, mask, 1);
    }
    if (!l->sheltered && s->weather.acid > 0) drain(s, 0.35f * s->weather.acid * (1 - g->water) * dt);

    const float radiation = biome_radiation(b) * (1 - g->radiation) * (r && r->airtight ? 0.4f : 1);
    l->radiation = clampf(l->radiation + (radiation * 0.5f - 0.001f * l->radiation) * dt, 0, 100);
    if (l->radiation > 30) drain(s, 0.005f * (l->radiation - 30) * dt);
}

static int danger_near(const sim *s) {
    if (s->raid_active) return 1;
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *const c = &s->creatures[i];
        if (c->used && (c->mode == CM_CHASE || c->mode == CM_ATTACK || c->mode == CM_RAID) && v3_dist(c->body.pos, s->player.body.pos) < 40) return 1;
    }
    return 0;
}

static void sleep_tick(sim *s) {
    survival *const l = &s->player.life;
    if (!l->sleeping) return;
    const float day = day_fraction(s->time);
    const char *why = 0;
    if (day > 0.27f && day < 0.72f) why = "Good morning";
    else if (danger_near(s)) why = "Something woke you up";
    else if (l->body_temp < 35.5f || l->body_temp > 39) why = l->body_temp < 37 ? "You wake up freezing" : "You wake up sweating";
    else if (l->food <= 1 || l->water <= 1) why = "Hunger and thirst wake you up";
    if (!why) return;
    l->sleeping = 0;
    sim_message(s, "%s", why);
}

void survival_tick(sim *s) {
    player *const p = &s->player;
    survival *const l = &p->life;
    if (l->dead) return;
    const float dt = l->sleeping ? SIM_DT * SLEEP_RATE : SIM_DT;
    const gear g = worn_gear(s);
    l->armor = g.armor * 100;
    l->insulation_cold = g.cold;
    l->insulation_heat = g.heat;
    const room *const r = room_at(s, p->body.pos);
    l->sheltered = (u8)(r || is_sheltered(s, p->body.pos));
    if (s->cheats.god) {
        *l = (survival){ .health = 100, .stamina = 100, .food = 100, .water = 100, .body_temp = 37, .air_temp = l->air_temp, .armor = l->armor,
                         .insulation_cold = g.cold, .insulation_heat = g.heat, .sheltered = l->sheltered, .sleeping = l->sleeping };
        sleep_tick(s);
        return;
    }
    const float speed = sqrtf(p->body.vel.x * p->body.vel.x + p->body.vel.z * p->body.vel.z);
    const float work = l->sleeping ? 0.6f : 1 + (speed > 1 ? 0.3f : 0) + (p->sprinting ? 1.2f : 0);
    l->food = maxf(l->food - FOOD_PER_S * work * (1 + 0.15f * maxf(36.5f - l->body_temp, 0)) * dt, 0);
    l->water = maxf(l->water - WATER_PER_S * work * (1 + 0.6f * maxf(l->body_temp - 37.3f, 0) + (l->air_temp > 32 ? 0.5f : 0)) * dt, 0);
    if (l->food <= 0) drain(s, 0.10f * dt);
    if (l->water <= 0) drain(s, 0.20f * dt);

    /* Sprinting and swimming are charged in player.c */
    if (!p->sprinting && (!p->in_water || p->body.grounded)) {
        const float rest = 14 * (l->food > 10 && l->water > 10 ? 1 : 0.4f) * (l->body_temp < 35 ? 0.5f : 1) * (speed > 1 ? 0.7f : 1);
        l->stamina = clampf(l->stamina + rest * dt, 0, 100);
    }
    temperature_tick(s, &g, r, dt);
    poison_tick(s, &g, r, dt);

    if (l->bleeding > 0) {
        drain(s, 0.025f * l->bleeding * dt);
        /* Open wounds in dirt may fester */
        if (l->infection <= 0 && rng_f(&s->rng) < 0.0002f * l->bleeding * dt) l->infection = 5;
        l->bleeding = maxf(l->bleeding - 0.25f * dt, 0);
    }
    if (l->infection > 0) {
        const int fit = l->food > 40 && l->water > 40 && l->toxicity < 30;
        l->infection = clampf(l->infection + (l->infection < 25 && fit ? -0.04f : 0.03f) * dt, 0, 100);
        if (l->infection > 50) drain(s, 0.006f * (l->infection - 50) * dt);
    }
    if (l->fracture && rng_f(&s->rng) < dt / (DAY_SECONDS * (l->sleeping ? 0.5f : 1))) l->fracture = 0;
    if (!l->dead && l->food > 25 && l->water > 25 && l->bleeding <= 0 && l->infection < 25 && l->toxicity < 50 && l->radiation < 50 && l->body_temp > 35 && l->body_temp < 39)
        l->health = minf(l->health + (l->sleeping ? 0.12f : 0.2f) * dt, 100);
    sleep_tick(s);
}
