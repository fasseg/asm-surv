/* The body: hunger, thirst, temperature, poison, radiation, wounds, sleep, death. */
#include "sim/sim.h"
#include "world/caves.h"
#include <stdio.h>

#define FOOD_PER_S (100 / (2 * DAY_SECONDS))   /* a full bar lasts two idle days, water one */
#define WATER_PER_S (100 / DAY_SECONDS)
#define FIRE_REACH 5.0f
#define BED_COVER 6.0f                         /* a blanket: degrees of cold protection while asleep */
#define ROOM_KEEPS 5.0f                        /* a closed room without a fire is so much warmer than the cold outside, up to ROOM_MILD */
#define ROOM_MILD 15.0f
#define ROOF_LETS 0.4f                         /* of rain, acid and driving snow, under a roof whose sides are open */
#define ROOF_DUST 0.6f                         /* and of dust */
#define SNUG 26.0f                             /* cold protection of a whole set of fur: a blizzard gets no hold on whoever wears it */

typedef struct gear { float armor, cold, heat, water, dust, toxin, radiation; } gear; /* cold and heat in degrees, the rest in 0..1 */

static void wear_down(sim *s, u32 who, item_stack *st, int points) {
    if (stack_empty(st) || !st->durability || points <= 0) return;
    if (st->durability > points) { st->durability = (u16)(st->durability - points); return; }
    st->durability = 0;
    sim_emit_to(s, who, EV_ITEM_BROKE, s->players[who].body.pos, st->item, st->item, 0);
}

/* Percentages add up. Broken gear only keeps a fifth of its warmth and nothing else. */
static gear worn_gear(const sim *s, u32 who) {
    gear g = { 0 };
    for (int i = 0; i < WEAR_COUNT; i++) {
        const item_stack *const st = &s->players[who].worn[i];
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

static int corpse_new(sim *s, u32 who, vec3 pos) {
    static const box corpse_box = { { 0, 0.2f, 0 }, { 0.45f, 0.2f, 0.3f } };
    for (int i = container_slot(s); i >= 0;) {
        container *const c = &s->containers[i];
        *c = (container){ .used = 1, .slots = CONTAINER_SLOTS, .looted = 1, .kind = 2, .owner = NONE32, .pos = pos, .player = (u16)person_of(s, who) };
        for (int k = 0; k < CONTAINER_SLOTS; k++) c->slot[k] = EMPTY_STACK;
        c->body = phys_add(s->phys, BODY_LOOT, (u32)i, pos, 0, 1, &corpse_box, 1);
        s->container_top = maxi(s->container_top, i + 1);
        return i;
    }
    return -1;
}

void player_drop_corpse(sim *s, u32 who) {
    player *const p = &s->players[who];
    int crate = -1, made = 0;
    /* The bag, what is worn, then what was being worked on */
    for (int i = 0; i < BAG_SLOTS + WEAR_COUNT + QUEUE_LEN * 6; i++) {
        const int q = i - BAG_SLOTS - WEAR_COUNT;
        item_stack *const st = i < BAG_SLOTS ? &p->bag[i] : q < 0 ? &p->worn[i - BAG_SLOTS] : &p->craft[q / 6].inputs[q % 6];
        while (!stack_empty(st)) {
            if (crate >= 0 && !slots_add(s->c, s->containers[crate].slot, CONTAINER_SLOTS, st)) break;
            crate = corpse_new(s, who, v3_add(p->body.pos, v3(0.9f * (float)made++, 0, 0)));
            if (crate < 0) { drop_spawn(s, *st, v3_add(p->body.pos, v3(0, 0.5f, 0)), v3(0, 0, 0)); *st = EMPTY_STACK; }
        }
        *st = EMPTY_STACK;
    }
    for (int i = 0; i < QUEUE_LEN; i++) { p->craft[i].count = p->craft[i].recipe = 0; p->craft[i].progress = 0; }
}

static void die_now(sim *s, u32 who, harm_kind how, u32 what) {
    player *const p = &s->players[who];
    survival *const l = &p->life;
    if (l->dead) return;
    p->harm = (u8)how; p->harm_what = (u16)what;
    l->health = 0;
    l->dead = 1;
    l->sleeping = 0;
    p->doing = p->doing_arg = 0; p->seat = 0;         /* he falls where he sat */
    p->open_container = p->open_device = NONE32;
    p->stats.deaths++;
    sim_emit_by(s, who, EV_PLAYER_DIED, p->body.pos, what, (u16)how, 0);     /* index, id: of what */
    player_drop_corpse(s, who);
}

/* What wears the body down without a blow. Several may at a time: the death is of the one that takes most, see body_tick */
static void drain(sim *s, u32 who, float points, harm_kind how) {
    player *const p = &s->players[who];
    if (p->cheats.god || p->life.dead || points <= 0) return;
    if (points > p->seep_points) { p->seep = (u8)how; p->seep_points = points; }
    p->life.health -= points;
    if (p->life.health <= 0) die_now(s, who, (harm_kind)p->seep, 0);
}

static void hurt(sim *s, u32 who, float points, vec3 from, harm_kind how, u32 what) {
    if (!player_active(s, who)) return;
    player *const p = &s->players[who];
    if (p->cheats.god || p->life.dead || !(points > 0)) return;
    p->life.sleeping = 0;
    p->harm = (u8)how; p->harm_what = (u16)what;
    sim_event *const e = sim_emit_by(s, who, EV_PLAYER_HURT, p->body.pos, 0, 0, points);
    e->pos2 = from;
    doing_hit(s, who, from);
    p->life.health -= points;
    if (p->life.health <= 0) die_now(s, who, how, what);
}
void player_hurt(sim *s, u32 who, float points, vec3 from, harm_kind how) { hurt(s, who, points, from, how, 0); }

/* Every wound a player takes from outside comes through here, and so does the question whether another player may deal it. */
void player_damage(sim *s, u32 who, float points, damage_type type, vec3 from, u32 by, harm_kind how, u32 what) {
    if (!player_active(s, who) || !may_hurt(s, by, who)) return;
    player *const p = &s->players[who];
    if (p->cheats.god || p->life.dead || !(points > 0)) return;
    const gear g = worn_gear(s, who);
    static const float effect[DMG_COUNT] = { [DMG_BLUNT] = 0.8f, [DMG_SLASH] = 1, [DMG_PIERCE] = 0.9f, [DMG_BULLET] = 0.75f,
                                             [DMG_ENERGY] = 0.6f, [DMG_FIRE] = 0.4f, [DMG_SHOCK] = 0.4f, [DMG_EXPLOSIVE] = 0.7f };
    float armor = g.armor * (type < DMG_COUNT ? effect[type] : 1);
    if (type == DMG_FIRE) armor += 0.01f * maxf(g.heat, 0);
    const float through = points * (1 - clampf(armor, 0, 0.85f));
    for (int i = 0; i < WEAR_COUNT; i++) {
        item_stack *const st = &p->worn[i];
        if (!stack_empty(st) && s->c->items[st->item].stats.v[STAT_armor] > 0) wear_down(s, who, st, 1 + (int)(points * 0.1f));
    }
    skill_gain(s, who, SKILL_COMBAT, 0.05f);
    if (by < MAX_PLAYERS || (by & ~0xffffu) == BY_PERSON) fight_mark(s, by, who);
    /* whose it was: a creature's kind as the caller says, else the person behind `by` */
    const u32 whose = by < MAX_PLAYERS ? person_of(s, by) : (by & ~0xffffu) == BY_PERSON ? by & 0xffffu : NOBODY;
    hurt(s, who, through, from, how, how == HARM_CREATURE ? what : whose < MAX_PEOPLE ? whose + 1 : 0);
}

/* Raiders at work, something on the hunt, or a beast right there */
static int threatened(const sim *s, vec3 pos) {
    const base_state *const b = raid_at(s, pos);
    if (b && b->raid >= RAID_FIRST_WAVE && hypotf(b->pos.x - pos.x, b->pos.z - pos.z) < 100) return 1;
    for (int i = 0; i < s->creature_top; i++) {
        const creature *const c = &s->creatures[i];
        if (!c->used || c->mode == CM_DEAD) continue;
        const creature_def *const d = &s->c->creatures[c->def];
        const int hunts = c->mode == CM_CHASE || c->mode == CM_ATTACK || c->mode == CM_RAID, beast = d->damage > 0 && d->mind != MIND_PREY;
        if ((hunts || beast) && v3_dist(c->body.pos, pos) < (hunts ? 40 : 25)) return 1;
    }
    return 0;
}
/* The camp, or the nearest quiet spot around it when the trouble is there */
static vec3 quiet_place(const sim *s, vec3 camp) {
    if (!threatened(s, camp)) return camp;
    static const float away[] = { 60, 110, 160, 220 };
    for (int k = 0; k < 32; k++) {
        const float r = away[k / 8], a = (float)(k % 8) * PI_F / 4;
        vec3 at = v3(camp.x + r * cosf(a), 0, camp.z + r * sinf(a));
        at.y = terrain_height(s->ground, at.x, at.z);
        u32 body[1];
        if (at.y > SEA_LEVEL + 0.5f && !phys_sphere(s->phys, v3_add(at, v3(0, 1, 0)), 0.8f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), body, 1) && !threatened(s, at)) return at;
    }
    return camp;
}

/* In their bed, but nobody wakes up among enemies: while it is under attack, at the camp. The bed stays theirs */
void player_respawn(sim *s, u32 who) {
    player *const p = &s->players[who];
    if (!p->life.dead) return;
    vec3 at = p->spawn;
    if (p->bed_piece < MAX_PIECES && s->pieces[p->bed_piece].used && s->pieces[p->bed_piece].def < s->c->piece_count &&
        s->c->pieces[s->pieces[p->bed_piece].def].device == DEVICE_BED) {
        at = v3_add(s->pieces[p->bed_piece].pos, v3(0, 0.6f, 0));
        if (threatened(s, at)) {
            at = quiet_place(s, player_shore(s, who));
            sim_message(s, who, "Your bed is under attack. You wake up at the old camp");
        }
    } else {
        if (p->bed_piece != NONE32) { p->bed_piece = NONE32; at = p->spawn = player_shore(s, who); }
        at = quiet_place(s, at);
    }
    p->body = (capsule_state){ .pos = at, .ground_normal = { 0, 1, 0 }, .ground_body = PHYS_NONE };
    p->fall_speed = p->reload = p->draw = p->swing = 0;
    p->life = (survival){ .health = 60, .stamina = 100, .food = 50, .water = 50, .body_temp = 37 };
    p->harm = p->seep = 0; p->harm_what = 0; p->seep_points = 0;
}

void harm_text(const sim *s, u32 how, u32 what, u32 victim, const char *name, char *out, size_t size) {
    static const char *const mine[HARM_COUNT] = { [HARM_TRAP] = "Killed by spikes", [HARM_FIRE] = "Burned to death", [HARM_FALL] = "Fell to your death", [HARM_DROWN] = "Drowned",
        [HARM_FOOD] = "Killed by what you ate", [HARM_HUNGER] = "Starved", [HARM_THIRST] = "Died of thirst", [HARM_COLD] = "Froze to death", [HARM_HEAT] = "Died of the heat",
        [HARM_TOXIN] = "Poisoned by toxins", [HARM_ACID] = "Killed by acid rain", [HARM_DUST] = "Choked in the dust storm", [HARM_RADIATION] = "Died of radiation",
        [HARM_BLEEDING] = "Bled to death", [HARM_INFECTION] = "Died of an infection" };
    static const char *const theirs[HARM_COUNT] = { [HARM_TRAP] = "was killed by spikes", [HARM_FIRE] = "burned to death", [HARM_FALL] = "fell to their death", [HARM_DROWN] = "drowned",
        [HARM_FOOD] = "ate something bad and died", [HARM_HUNGER] = "starved", [HARM_THIRST] = "died of thirst", [HARM_COLD] = "froze to death", [HARM_HEAT] = "died of the heat",
        [HARM_TOXIN] = "was poisoned by toxins", [HARM_ACID] = "was killed by acid rain", [HARM_DUST] = "choked in the dust storm", [HARM_RADIATION] = "died of radiation",
        [HARM_BLEEDING] = "bled to death", [HARM_INFECTION] = "died of an infection" };
    char by[2 * NAME_SIZE] = "";
    const u32 whom = what - 1;                          /* for all but creatures */
    const int self = how != HARM_CREATURE && what && whom == victim;
    const char *const whose = how != HARM_CREATURE && what && whom < MAX_PEOPLE && s->people[whom].used && s->people[whom].name[0] ? s->people[whom].name : 0;
    const char *const head = name ? name : "", *const was = name ? " was killed" : "Killed", *const own = name ? "their" : "your";
    if (size) out[0] = 0;
    switch (how) {
    case HARM_CREATURE:
        if (what && what - 1 < (u32)s->c->creature_count) {
            const char *const n = s->c->creatures[what - 1].name;
            const char first = (char)(*n | 32);
            snprintf(by, sizeof by, "%s %c%s", strchr("aeiou", first) ? "an" : "a", first, n + 1);
        } else snprintf(by, sizeof by, "a creature");
        break;
    case HARM_PLAYER: snprintf(by, sizeof by, "%s", self ? "" : whose ? whose : "another survivor"); if (self) snprintf(by, sizeof by, "%s own hand", own); break;
    case HARM_TURRET: if (whose && !self) snprintf(by, sizeof by, "%s's turret", whose); else snprintf(by, sizeof by, self ? "%s own turret" : "a turret", own); break;
    case HARM_BLAST: if (whose && !self) snprintf(by, sizeof by, "%s's explosive", whose); else snprintf(by, sizeof by, self ? "%s own explosive" : "an explosion", own); break;
    default:
        if (how < HARM_COUNT && mine[how]) { if (name) snprintf(out, size, "%s %s", name, theirs[how]); else snprintf(out, size, "%s", mine[how]); }
        return;
    }
    snprintf(out, size, "%s%s by %s", head, was, by);
}

/* --- eating and medicine --- */

int consume_item(sim *s, u32 who, u32 slot) {
    item_stack *const st = slot_ptr(s, who, slot);
    player *const p = &s->players[who];
    if (!st || stack_empty(st) || p->life.dead) return 0;
    const item_def *const d = &s->c->items[st->item];
    survival *const l = &p->life;
    const int eats = d->food > 0, drinks = d->drink > 0;
    const int heals = d->heal != 0 || d->cure_toxin > 0 || d->cure_radiation > 0 || d->cure_infection > 0 || d->stop_bleeding > 0 || d->splint > 0;
    if (!eats && !drinks && !heals && d->stamina <= 0 && d->warmth == 0) return 0;
    if (eats && !drinks && !heals && l->food > 99) { sim_message(s, who, "You are full"); return 0; }
    if (drinks && !eats && !heals && l->water > 99) { sim_message(s, who, "You are not thirsty"); return 0; }
    const float q = 0.8f + 0.004f * st->quality;
    const int stale = d->spoil_hours > 0 && st->durability < 250;
    l->food = clampf(l->food + d->food * q, 0, 100);
    l->water = clampf(l->water + d->drink, 0, 100);
    l->stamina = clampf(l->stamina + d->stamina * q, 0, 100);
    /* Hot food helps the cold, a cold drink the overheated */
    const float warmth = d->warmth > 0 ? d->warmth : d->warmth - DRINK_COOLS * d->drink;
    l->body_temp += warmth > 0 ? minf(warmth, maxf(37 - l->body_temp, 0)) : maxf(warmth, minf(37 - l->body_temp, 0));
    l->toxicity = clampf(l->toxicity - d->cure_toxin * q, 0, 100);
    l->radiation = clampf(l->radiation - d->cure_radiation * q, 0, 100);
    l->infection = clampf(l->infection - d->cure_infection * q, 0, 100);
    l->bleeding = clampf(l->bleeding - d->stop_bleeding * q, 0, 100);
    if (d->splint > 0) l->fracture = 0;
    if (stale && rng_f(&s->rng) < 0.3f) l->infection = clampf(l->infection + 15, 0, 100);
    sim_emit_by(s, who, eats ? EV_EAT : drinks ? EV_DRINK : EV_HEAL, p->body.pos, st->item, st->item, 0);
    if (eats || drinks) player_do(s, who, eats ? DOING_EAT : DOING_DRINK, 0, doing_seconds[eats ? DOING_EAT : DOING_DRINK]);
    const float heal = d->heal;
    st->count--;
    if (!st->count) *st = EMPTY_STACK;
    if (heal > 0) l->health = clampf(l->health + heal * q, 0, 100);
    else if (heal < 0) player_hurt(s, who, -heal, p->body.pos, HARM_FOOD); /* may die, so nothing touches the slot after this */
    return 1;
}

/* --- every tick --- */

/* Everything hot enough to warm somebody, found once per tick for all players */
typedef struct fires { u16 device[MAX_DEVICES]; int count; } fires;
static void fires_find(const sim *s, fires *f) {
    f->count = 0;
    for (int i = 0; i < s->device_top; i++) {
        const device *const d = &s->devices[i];
        if (d->used && d->temperature >= 60 && d->piece < MAX_PIECES) f->device[f->count++] = (u16)i;
    }
}

static float fire_warmth(const sim *s, const fires *f, vec3 pos) {
    float best = 0;
    for (int i = 0; i < f->count; i++) {
        const device *const d = &s->devices[f->device[i]];
        const float r = v3_dist(s->pieces[d->piece].pos, pos);
        if (r < FIRE_REACH) best = maxf(best, 24 * (1 - r / FIRE_REACH) * clampf(d->temperature / 300, 0, 1));
    }
    return best;
}

/* Whether the sun is on their head, as high as they carry it: who sits down behind a low rock is in its shade */
static int in_sun(const sim *s, u32 who) {
    ray_hit hit;
    return sun_height(s->time) > 0 && !phys_raycast(s->phys, player_eye(s, who), sun_direction(s->time), 300, BODY_SOLID, PHYS_NONE, &hit);
}

/* Whether walls stand around them: something within a hall's width on three quarters of all sides, at the height of the waist */
static int walled(const sim *s, vec3 pos) {
    int hits = 0;
    for (int i = 0; i < 8; i++) {
        ray_hit hit;
        const float a = ((float)i + 0.5f) * PI_F / 4;
        hits += phys_raycast(s->phys, v3_add(pos, v3(0, 0.9f, 0)), v3(cosf(a), 0, sinf(a)), 14, BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_TERRAIN), PHYS_NONE, &hit);
        if (hits + 7 - i < 6) return 0;
    }
    return 1;
}

/* The air at a place and time, with what a room and a fire add */
static float air_around(const sim *s, vec3 pos, double when, const room *r, float fire) {
    float outside = air_temperature(&s->weather, terrain_biome(s->ground, pos.x, pos.z), when, pos.y);
    /* Rock keeps the air of a cave as the whole day has it: cooler than the noon outside, warmer than the night */
    if (s->ground->cave_count && cave_in(s->ground, v3_add(pos, v3(0, 1, 0))) >= 0)
        outside = (outside + air_temperature(&s->weather, terrain_biome(s->ground, pos.x, pos.z), when + 0.5 * DAY_SECONDS, pos.y)) * 0.5f;
    if (!r) return outside + fire;
    const int own = r->airtight || r->heated;                    /* it has a temperature of its own */
    float air = own ? r->temperature : outside;
    if (air > outside - 1) air = maxf(air, minf(outside + ROOM_KEEPS, ROOM_MILD));       /* not in a cold store */
    return air + (own ? fire * 0.4f : fire);
}

/* Clothes and blankets shift the range the body can hold by itself. Body temperature drifts to a balance outside of it. */
static void temperature_tick(sim *s, u32 who, const gear *g, const room *r, int roof, const fires *hot, float dt) {
    player *const p = &s->players[who];
    survival *const l = &p->life;
    const vec3 pos = p->body.pos;
    const float fire = fire_warmth(s, hot, pos), air = air_around(s, pos, s->time, r, fire), let = l->sheltered ? 0 : roof ? ROOF_LETS : 1;
    l->air_temp = air;

    float wet = -0.35f - 0.02f * maxf(air - 10, 0) - 0.08f * fire;
    if (p->in_water) wet = 40;
    else if (let > 0 && s->weather.rain > 0) wet = 1.5f * let * s->weather.rain * (1 - g->water);
    l->wetness = clampf(l->wetness + wet * dt, 0, 100);

    float feel = air - 0.1f * l->wetness;
    if (!l->sheltered && air < 20) feel -= 0.3f * s->weather.wind;
    /* On hot days the sun burns down on whoever has neither a roof nor the shadow of a rock, a wall or a mountain */
    const int sunny = !roof && air > 28 && in_sun(s, who);
    if (sunny) feel += 6 * maxf(sun_height(s->time), 0) * clampf(1.2f - s->weather.cloud, 0, 1) * clampf((air - 28) / 6, 0, 1);
    const float effort = p->sprinting ? 4 : 0;
    const float low = 15 - effort - g->cold - (l->sleeping ? BED_COVER : 0), high = 33 - effort + g->heat - 0.2f * g->cold - (l->water <= 0 ? 4 : 0);     /* the dry do not sweat */
    float balance = 37;
    if (feel < low) balance -= 0.28f * (low - feel);
    else if (feel > high) balance += 0.2f * (feel - high);
    if (l->infection > 40) balance += 0.02f * (l->infection - 40);
    /* Driving snow takes the warmth away several times as fast as still cold, unless there is a roof, a fire or fur */
    const float bitten = let * s->weather.snow * (1 - clampf(g->cold / SNUG, 0, 1)) * (1 - clampf(fire / 10, 0, 1));
    /* And so does a burning sun heat it up */
    const float burnt = sunny ? clampf((feel - high - 4) / 8, 0, 1) : 0;
    /* Warming up is much quicker than cooling down */
    const int away = fabsf(balance - 37) > fabsf(l->body_temp - 37);
    l->body_temp += (balance - l->body_temp) * (1 - expf(-dt / (away ? 300.0f / (1 + 2 * maxf(bitten, burnt)) : 70.0f)));
    l->body_temp = weather_spares(s, who) ? clampf(l->body_temp, 35.5f, 38.5f) : clampf(l->body_temp, 25, 43);
    const float below = 35 - l->body_temp;
    if (below > 0) drain(s, who, 0.06f * (below + 4 * bitten * minf(below, 2.5f)) * dt, HARM_COLD);
    if (l->body_temp > 39) drain(s, who, 0.3f * (l->body_temp - 39) * dt, HARM_HEAT);
    /* Nobody is woken by a cold that is getting less: they came in from it and warm up under the blanket */
    if (l->sleeping && l->body_temp < 35.5f && balance < l->body_temp) { l->sleeping = 0; sim_message(s, who, "You wake up freezing"); }
}

/* Why it is too cold to sleep at that place, or 0: what the body would come to under the blanket in the coldest hour to come */
const char *cold_bed(const sim *s, u32 who, vec3 pos) {
    fires hot;
    fires_find(s, &hot);
    const gear g = worn_gear(s, who);
    const room *const r = room_at(s, pos);
    const float fire = fire_warmth(s, &hot, pos), wind = r || (is_sheltered(s, pos) && walled(s, pos)) ? 0 : 0.3f * s->weather.wind;
    const float hour = day_fraction(s->time), ahead = hour < 0.1f ? 0.1f - hour : hour > 0.5f ? 1.1f - hour : 0;
    const float feel = air_around(s, pos, s->time + (double)ahead * DAY_SECONDS, r, fire) - wind - 0.1f * s->players[who].life.wetness;
    if (37 - 0.28f * maxf(15 - g.cold - BED_COVER - feel, 0) >= 35.6f) return 0;
    return fire > 5 ? "Too cold to sleep here, even with a fire. Warmer clothes help" : r ? "Too cold to sleep here. A fire nearby would do" : "Too cold to sleep here. A fire nearby or a closed room would do";
}

static void poison_tick(sim *s, u32 who, const gear *g, const room *r, int roof, float dt) {
    player *const p = &s->players[who];
    survival *const l = &p->life;
    const vec3 pos = p->body.pos;
    const biome b = at_camp(s, pos) ? BIOME_FOREST : terrain_biome(s->ground, pos.x, pos.z);   /* nobody camps in marsh gas */
    const int spared = weather_spares(s, who);
    const float open = spared ? 0 : r && r->airtight ? 1 - clampf(r->clean, 0, 1) : 1;
    /* A roof keeps most of the acid off, walls around it the rest. Marsh gas creeps in through every gap */
    weather around = s->weather;
    around.acid *= r ? 0 : l->sheltered ? 0.2f : roof ? ROOF_LETS : 1;
    const float toxin = biome_toxicity(&around, b, pos.y) * open;
    const float dust = l->sheltered ? 0 : (roof ? ROOF_DUST : 1) * s->weather.dust * 0.8f * open;
    const float exposure = toxin * (1 - g->toxin) + dust * (1 - g->dust);
    /* The body copes with a little all the time, so mild places are liveable */
    l->toxicity = clampf(l->toxicity + (exposure * 0.6f - 0.06f - 0.001f * l->toxicity) * dt, 0, 100);
    if (l->toxicity > 50) drain(s, who, 0.012f * (l->toxicity - 50) * dt, HARM_TOXIN);

    /* Filters clog with what they stop */
    item_stack *const mask = &p->worn[WEAR_FACE];
    if (!stack_empty(mask) && mask->durability) {
        const item_stats *const v = &s->c->items[mask->item].stats;
        const float load = (v->v[STAT_toxin] > 0 ? toxin : 0) + (v->v[STAT_dust] > 0 ? dust : 0);
        if (load > 0.01f && rng_f(&s->rng) < load * 0.5f * dt) wear_down(s, who, mask, 1);
    }
    if (!l->sheltered && !spared) {
        const float acid = 0.5f * (roof ? ROOF_LETS : 1) * s->weather.acid * (1 - g->water), grit = 0.4f * (roof ? ROOF_DUST : 1) * s->weather.dust * (1 - g->dust);
        drain(s, who, (acid + grit) * dt, acid >= grit ? HARM_ACID : HARM_DUST);
    }

    const float radiation = biome_radiation(b) * (1 - g->radiation) * (r && r->airtight ? 0.4f : 1);
    l->radiation = clampf(l->radiation + (radiation * 0.5f - 0.001f * l->radiation) * dt, 0, 100);
    if (l->radiation > 30) drain(s, who, 0.005f * (l->radiation - 30) * dt, HARM_RADIATION);
}

/* What keeps somebody from sleeping, or 0 */
const char *danger_near(const sim *s, u32 who) {
    const vec3 pos = s->players[who].body.pos;
    if (raid_near(s, pos)) return "Raiders";
    for (int i = 0; i < s->creature_top; i++) {
        const creature *const c = &s->creatures[i];
        if (c->used && (c->mode == CM_CHASE || c->mode == CM_ATTACK || c->mode == CM_RAID) && v3_dist(c->body.pos, pos) < 40) return s->c->creatures[c->def].name;
    }
    return 0;
}

static void sleep_tick(sim *s, u32 who) {
    survival *const l = &s->players[who].life;
    if (!l->sleeping) return;
    const float day = day_fraction(s->time);
    const char *why = 0, *const danger = danger_near(s, who);
    char text[64];
    if (day > 0.27f && day < 0.72f) why = "Good morning";
    else if (danger) { snprintf(text, sizeof text, "You wake up: %.40s nearby", danger); why = text; }
    else if (l->body_temp > 39) why = "You wake up sweating";
    else if (l->food <= 1 || l->water <= 1) why = l->water > 1 ? "Hunger wakes you up" : l->food > 1 ? "Thirst wakes you up" : "Hunger and thirst wake you up";
    if (!why) return;
    l->sleeping = 0;
    sim_message(s, who, "%s", why);
}

static void body_tick(sim *s, u32 who, const fires *hot) {
    player *const p = &s->players[who];
    survival *const l = &p->life;
    if (l->dead) return;
    p->seep_points *= 0.5f;                             /* what took most a tick ago still counts, so that the order of the checks decides nothing */
    /* Alone, the sleeper's body runs through the night with the clock. With others around the clock keeps its pace,
     * and a night in bed is worth it because sleep mends five times as fast as being up. */
    const int skipping = l->sleeping && !s->rules.online;
    const float dt = skipping ? SIM_DT * SLEEP_RATE : SIM_DT;
    const gear g = worn_gear(s, who);
    l->armor = g.armor * 100;
    l->insulation_cold = g.cold;
    l->insulation_heat = g.heat;
    if (s->ground->cave_count) {                /* their map knows a cave from when they first stand in it */
        const int in = cave_in(s->ground, v3_add(p->body.pos, v3(0, 1, 0)));
        if (in >= 0) p->caves_seen |= 1u << in;
    }
    const room *const r = room_at(s, p->body.pos);
    /* Sheltered is who has a closed room around them, or a roof and walls on three of four sides. A roof alone keeps off
     * the sun and most of the rain, not wind and dust. The walls are looked at four times a second */
    const int roof = r || is_sheltered(s, p->body.pos);
    if (r || !roof) l->sheltered = r != 0;
    else if ((s->tick + who) % 15 == 0) l->sheltered = (u8)walled(s, p->body.pos);
    if (p->cheats.god) {
        *l = (survival){ .health = 100, .stamina = 100, .food = 100, .water = 100, .body_temp = 37, .air_temp = l->air_temp, .armor = l->armor,
                         .insulation_cold = g.cold, .insulation_heat = g.heat, .sheltered = l->sheltered, .sleeping = l->sleeping };
        sleep_tick(s, who);
        return;
    }
    const float speed = sqrtf(p->body.vel.x * p->body.vel.x + p->body.vel.z * p->body.vel.z);
    const float work = l->sleeping ? 0.6f : 1 + (speed > 1 ? 0.3f : 0) + (p->sprinting ? 1.2f : 0);
    const float food = l->food, water = l->water;
    l->food = maxf(l->food - FOOD_PER_S * work * (1 + 0.15f * maxf(36.5f - l->body_temp, 0)) * dt, 0);
    l->water = maxf(l->water - WATER_PER_S * work * (1 + 1.2f * maxf(l->body_temp - 37.3f, 0) + (l->air_temp > 32 ? 0.5f : 0)) * dt, 0);
    /* Said once on the way down: below 25 nothing heals, at nothing it costs health */
    if (food > 25 && l->food <= 25) sim_message(s, who, "You are hungry. Wounds do not heal until you eat");
    if (food > 0 && l->food <= 0) sim_message(s, who, "You are starving. Eat something");
    if (water > 25 && l->water <= 25) sim_message(s, who, "You are thirsty. Wounds do not heal until you drink");
    if (water > 0 && l->water <= 0) sim_message(s, who, "You are dying of thirst. Drink something");
    if (l->food <= 0) drain(s, who, 0.10f * dt, HARM_HUNGER);
    if (l->water <= 0) drain(s, who, 0.20f * dt, HARM_THIRST);

    /* Sprinting and swimming are charged in player.c */
    if (!p->sprinting && (!p->in_water || p->body.grounded)) {
        const float rest = 14 * (l->food > 10 && l->water > 10 ? 1 : 0.4f) * (l->body_temp < 35 ? 0.5f : 1) * (speed > 1 ? 0.7f : 1);
        l->stamina = clampf(l->stamina + rest * dt, 0, 100);
    }
    temperature_tick(s, who, &g, r, roof, hot, dt);
    poison_tick(s, who, &g, r, roof, dt);

    if (l->bleeding > 0) {
        drain(s, who, 0.025f * l->bleeding * dt, HARM_BLEEDING);
        /* Open wounds in dirt may fester */
        if (l->infection <= 0 && rng_f(&s->rng) < 0.0002f * l->bleeding * dt) l->infection = 5;
        l->bleeding = maxf(l->bleeding - 0.25f * dt, 0);
    }
    if (l->infection > 0) {
        const int fit = l->food > 40 && l->water > 40 && l->toxicity < 30;
        l->infection = clampf(l->infection + (l->infection < 25 && fit ? -0.04f : 0.03f) * dt, 0, 100);
        if (l->infection > 50) drain(s, who, 0.006f * (l->infection - 50) * dt, HARM_INFECTION);
    }
    if (l->fracture && rng_f(&s->rng) < dt / (DAY_SECONDS * (l->sleeping ? 0.5f : 1))) l->fracture = 0;
    if (!l->dead && l->food > 25 && l->water > 25 && l->bleeding <= 0 && l->infection < 25 && l->toxicity < 50 && l->radiation < 50 && l->body_temp > 35 && l->body_temp < 39)
        l->health = minf(l->health + (!l->sleeping ? 0.2f : skipping ? 0.12f : 1.0f) * dt, 100);
    sleep_tick(s, who);
}

void survival_tick(sim *s) {
    fires hot;
    fires_find(s, &hot);
    for (u32 who = 0; who < (u32)s->player_top; who++)
        if (player_active(s, who)) body_tick(s, who, &hot);
}
