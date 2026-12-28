/* Player attacks, reloading, projectiles, explosions, turrets and shields. */
#include "sim/sim.h"

#define DEG (PI_F / 180)
#define GRAVITY 9.81f
#define PLAYER_RADIUS 0.35f
#define HAND_RATE 1.7f
#define HAND_REACH 1.7f
#define BLOW_ROW 1.5f               /* seconds from one blow to the next of the same row */
#define MINE_LIFE 7200.0f
#define SHIELD_CAPACITY 500.0f      /* damage a shield takes before it goes down */
#define SHIELD_RECOVERY 20.0f       /* damage recovered per second at full power */

typedef struct strike { body_kind kind; u32 index; float t; vec3 pos, normal; } strike;
/* by: 0 creature, 1 player, 2 turret. who: the player behind it (the turret's builder), NOBODY for a creature */
typedef struct blow { float damage, penetration; damage_type type; int by; u32 who; vec3 from; const item_stats *tool; u32 creature; /* by 0: its kind + 1 */ } blow;

static const item_def *def_of(const sim *s, const item_stack *st) { return &s->c->items[st->item]; }
static float combat_skill(const sim *s, u32 who) { return clampf(s->players[who].skill[SKILL_COMBAT] / 100, 0, 1); }
static int alive(const creature *c) { return c->used && c->mode != CM_DEAD; }
static float player_height(const sim *s, u32 who) { return s->players[who].crouching ? 1.2f : 1.8f; }

/* --- tracing --- */

/* Distance along the ray to a standing cylinder, or -1. */
static float ray_cylinder(vec3 o, vec3 d, vec3 base, float radius, float height, float max_t) {
    const float ox = o.x - base.x, oz = o.z - base.z;
    const float a = d.x * d.x + d.z * d.z, b = ox * d.x + oz * d.z, c = ox * ox + oz * oz - radius * radius;
    float t0 = 0, t1 = max_t;
    if (a > 1e-9f) {
        const float disc = b * b - a * c;
        if (disc < 0) return -1;
        const float root = sqrtf(disc);
        t0 = maxf(t0, (-b - root) / a);
        t1 = minf(t1, (-b + root) / a);
    } else if (c > 0) return -1;
    const float low = base.y - o.y, high = base.y + height - o.y;
    if (fabsf(d.y) > 1e-9f) {
        const float ya = low / d.y, yb = high / d.y;
        t0 = maxf(t0, minf(ya, yb));
        t1 = minf(t1, maxf(ya, yb));
    } else if (low > 0 || high < 0) return -1;
    return t0 <= t1 ? t0 : -1;
}

/* Nearest thing on a segment. Shooters are never hit by their own side: creatures only hit players, and turrets never do.
 * A player's shot meets other players only where they may hurt each other; otherwise it passes, so that nobody can
 * shield a creature or spoil a shot by standing in the line. Nobody hits themselves. */
static int trace(const sim *s, vec3 o, vec3 d, float max_t, int by, u32 who, u32 ignore_body, strike *out) {
    ray_hit h;
    *out = (strike){ .kind = BODY_NONE, .index = NONE32, .t = max_t, .pos = v3_mad(o, d, max_t), .normal = v3_mul(d, -1) };
    if (phys_raycast(s->phys, o, d, max_t, BODY_SOLID, ignore_body, &h))
        *out = (strike){ h.kind, h.owner, h.t, h.pos, h.normal };
    if (by) {
        for (u32 i = 0; i < (u32)s->creature_top; i++) {
            const creature *c = &s->creatures[i];
            if (!alive(c)) continue;
            const creature_def *def = &s->c->creatures[c->def];
            const float t = ray_cylinder(o, d, c->body.pos, def->radius, def->height, out->t);
            if (t < 0 || t >= out->t) continue;
            *out = (strike){ BODY_CREATURE, i, t, v3_mad(o, d, t), v3_mul(d, -1) };
        }
    }
    /* Online `who` is whom the rules are asked about: the shooter, or BY_PERSON | the owner of a turret, which alone
     * never met a player. Whom it may not hurt it passes through */
    if (!by || (s->rules.pvp && (by == 1 || s->rules.online))) {
        for (u32 i = 0; i < (u32)s->player_top; i++) {
            const player *p = &s->players[i];
            if (!player_active(s, i) || p->life.dead || (by && i == who)) continue;
            if (by && s->rules.online && !may_hurt(s, who, i)) continue;
            float t = ray_cylinder(o, d, p->body.pos, PLAYER_RADIUS, player_height(s, i), out->t);
            /* Who lies is hit where he is seen as well: along the bed, not only over its middle */
            for (int k = -1; k <= 1 && p->doing == DOING_LIE; k += 2) {
                const float end = ray_cylinder(o, d, v3_mad(p->body.pos, look_dir(p->seat_yaw, 0), 0.6f * (float)k), PLAYER_RADIUS, 0.45f, out->t);
                if (end >= 0 && (t < 0 || end < t)) t = end;
            }
            if (t >= 0 && t < out->t) *out = (strike){ BODY_PLAYER, i, t, v3_mad(o, d, t), v3_mul(d, -1) };
        }
    }
    return out->kind != BODY_NONE;
}

/* Is `to` in the open as seen from `from`? Hitting the wanted body itself counts as yes. */
static int sees_point(const sim *s, vec3 from, vec3 to, u32 ignore, body_kind kind, u32 owner) {
    const vec3 d = v3_sub(to, from);
    const float l = v3_len(d);
    ray_hit h;
    if (l < 0.05f || !phys_raycast(s->phys, from, v3_mul(d, 1 / l), l - 0.02f, BODY_SOLID, ignore, &h)) return 1;
    return h.kind == kind && h.owner == owner;
}

/* --- hits --- */

/* Penetration lowers the resistance that the damage functions apply later. */
static float pierce(float dmg, float resist, float penetration) {
    resist = clampf(resist, 0, 0.99f);
    return dmg * (1 - resist * (1 - clampf(penetration, 0, 1))) / (1 - resist);
}

static void hit_piece(sim *s, u32 index, vec3 pos, const blow *b) {
    if (index >= (u32)s->piece_top || !s->pieces[index].used) return;
    float dmg = pierce(b->damage, s->c->pieces[s->pieces[index].def].resist[b->type], b->penetration);
    if (!b->by) dmg = shield_absorb(s, pos, dmg);
    if (dmg <= 0) return;
    const u16 def = s->pieces[index].def;
    if (!may_break(s, b->who, index)) dmg = 0;   /* it lands and leaves no mark */
    piece_damage(s, index, dmg, b->type, b->who);
    sim_emit(s, EV_HIT_PIECE, pos, index, def, dmg);
}

static void hit_node(sim *s, u32 index, vec3 pos, const blow *b) {
    if (b->by != 1) return;
    /* Weapons that are no tools still chip away at things, slowly */
    item_stats tool = b->tool ? *b->tool : (item_stats){ 0 };
    const float least = b->damage * (b->type == DMG_EXPLOSIVE ? 0.05f : 0.01f);
    if (!b->tool || b->type == DMG_EXPLOSIVE)
        for (int k = STAT_chop; k <= STAT_dig; k++) tool.v[k] = maxf(tool.v[k], least);
    node_hit(s, b->who, index, &tool, pos);
}

static void apply_strike(sim *s, const strike *h, const blow *b) {
    switch (h->kind) {
    case BODY_CREATURE: {
        const creature *c = &s->creatures[h->index];
        const creature_def *def = &s->c->creatures[c->def];
        float dmg = pierce(b->damage, def->resist[b->type], b->penetration);
        if (h->pos.y > c->body.pos.y + def->height * 0.82f && b->type != DMG_EXPLOSIVE) dmg *= 1.6f;
        creature_damage(s, h->index, dmg, b->type, b->from, b->by == 1 ? b->who : NOBODY);
        if (b->by == 1) skill_gain(s, b->who, SKILL_COMBAT, minf(b->damage, 60) * 0.01f);
        break;
    }
    case BODY_PLAYER: {
        const float dmg = shield_absorb(s, h->pos, b->damage);
        if (dmg > 0) player_damage(s, h->index, dmg, b->type, b->from, b->by ? b->who : NOBODY, !b->by ? HARM_CREATURE : b->by == 2 ? HARM_TURRET : HARM_PLAYER, b->creature);
        break;
    }
    case BODY_PIECE: hit_piece(s, h->index, h->pos, b); break;
    case BODY_NODE: hit_node(s, h->index, h->pos, b); break;
    case BODY_NONE: break;
    default: sim_emit(s, EV_HIT_GROUND, h->pos, h->index, (u16)h->kind, b->damage)->pos2 = h->normal; break;
    }
}

void explosion(sim *s, vec3 pos, float radius, float damage, u32 by) {
    const int by_player = by < MAX_PLAYERS;
    if (radius <= 0) return;
    sim_emit(s, EV_EXPLOSION, pos, NONE32, 0, radius);
    noise_by(s, pos, 60 + radius * 12, by);
    const vec3 from = v3_add(pos, v3(0, 0.25f, 0));      /* so small bumps in the ground give no cover */
    for (u32 i = 0; i < (u32)s->creature_top; i++) {
        const creature *c = &s->creatures[i];
        if (!alive(c)) continue;
        const creature_def *def = &s->c->creatures[c->def];
        const vec3 mid = v3_add(c->body.pos, v3(0, def->height * 0.5f, 0));
        const float d = maxf(v3_dist(mid, from) - def->radius, 0);
        if (d >= radius || !sees_point(s, from, mid, PHYS_NONE, BODY_NONE, 0)) continue;
        creature_damage(s, i, damage * (1 - d / radius), DMG_EXPLOSIVE, pos, by);
    }
    /* One's own blast always hurts. Somebody else's only where player_damage lets it */
    for (u32 i = 0; i < (u32)s->player_top; i++) {
        if (!player_active(s, i) || s->players[i].life.dead) continue;
        const vec3 mid = v3_add(s->players[i].body.pos, v3(0, player_height(s, i) * 0.5f, 0));
        const float d = maxf(v3_dist(mid, from) - PLAYER_RADIUS, 0);
        /* the chair he sits on is no cover */
        const u32 seat = s->players[i].seat, under = seat && seat <= (u32)s->piece_top ? s->pieces[seat - 1].body : PHYS_NONE;
        if (d < radius && may_hurt(s, by, i) && sees_point(s, from, mid, under, BODY_NONE, 0)) {
            float dmg = damage * (1 - d / radius);
            if (!by_player) dmg = shield_absorb(s, mid, dmg);
            if (dmg > 0) player_damage(s, i, dmg, DMG_EXPLOSIVE, pos, by, HARM_BLAST, 0);
        }
    }
    /* Collect owners first: destroying one piece may remove others and their bodies */
    u32 bodies[192];
    struct { u32 owner; vec3 at; float dmg; u8 kind; } hit[192];
    const int n = phys_sphere(s->phys, pos, radius, BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_NODE), bodies, COUNT(bodies));
    int hits = 0;
    for (int i = 0; i < n; i++) {
        const phys_body *b = phys_get(s->phys, bodies[i]);
        if (!b || !b->box_count) continue;
        vec3 at = v3_add(b->pos, yaw_rotate(v3_mul(b->boxes[0].center, b->scale), b->yaw));
        const vec3 half = v3_mul(b->boxes[0].half, b->scale);
        /* Nearest point of the first box, a little inside */
        const vec3 local = yaw_rotate(v3_sub(from, at), -b->yaw);
        const vec3 near = v3(clampf(local.x, -half.x * 0.95f, half.x * 0.95f), clampf(local.y, -half.y * 0.95f, half.y * 0.95f),
                             clampf(local.z, -half.z * 0.95f, half.z * 0.95f));
        at = v3_add(at, yaw_rotate(near, b->yaw));
        const float d = v3_dist(at, from);
        if (d >= radius || !sees_point(s, from, at, PHYS_NONE, (body_kind)b->kind, b->owner)) continue;
        hit[hits].owner = b->owner; hit[hits].at = at; hit[hits].kind = b->kind;
        hit[hits++].dmg = damage * (1 - d / radius);
    }
    for (int i = 0; i < hits; i++) {
        const blow b = { .damage = hit[i].dmg, .type = DMG_EXPLOSIVE, .by = by_player ? 1 : 0, .who = by, .from = pos };       /* who: a turret's owner is asked about the wall too */
        if (hit[i].kind == BODY_PIECE) hit_piece(s, hit[i].owner, hit[i].at, &b);
        else hit_node(s, hit[i].owner, hit[i].at, &b);
    }
}

/* --- shields --- */

static float shield_capacity(const piece_def *d) { return d->power_store > 0 ? d->power_store * 5 : SHIELD_CAPACITY; }

/* device.timer of a shield is the damage taken lately. Above its capacity the shield is down until that has worn off. */
float shield_absorb(sim *s, vec3 pos, float dmg) {
    for (int i = 0; i < s->device_top && dmg > 0; i++) {
        device *d = &s->devices[i];
        if (!d->used || d->kind != DEVICE_SHIELD || d->satisfied < 0.5f || d->piece >= MAX_PIECES) continue;
        const piece *p = &s->pieces[d->piece];
        if (!p->used || !p->on) continue;
        const piece_def *def = &s->c->pieces[p->def];
        const float capacity = shield_capacity(def);
        if (d->timer >= capacity || v3_dist(p->pos, pos) > def->range) continue;
        d->timer += dmg;
        sim_emit(s, EV_BEAM, p->pos, d->piece, NONE16, dmg)->pos2 = pos;
        if (d->timer <= capacity) return 0;
        dmg = d->timer - capacity;
        d->timer = capacity * 2;
    }
    return dmg;
}

/* --- projectiles --- */

projectile *projectile_launch(sim *s, const projectile *p) {
    for (int i = 0; i < s->projectile_top; i++) {
        if (s->projectiles[i].used) continue;
        s->projectiles[i] = *p;
        s->projectiles[i].used = 1;
        if (!p->from_player) s->projectiles[i].owner = NOBODY;      /* a creature's: no player to credit or to spare */
        if (s->launched_count < COUNT(s->launched)) s->launched[s->launched_count++] = (u16)i;
        return &s->projectiles[i];
    }
    if (s->projectile_top >= MAX_PROJECTILES) return 0;
    if (s->launched_count < COUNT(s->launched)) s->launched[s->launched_count++] = (u16)s->projectile_top;
    projectile *const q = &s->projectiles[s->projectile_top++];
    *q = *p;
    q->used = 1;
    if (!p->from_player) q->owner = NOBODY;
    return q;
}

/* Arrows and thrown weapons can often be picked up again. */
static void leave_behind(sim *s, const projectile *p, vec3 pos, float chance) {
    if (p->kind == PROJ_SPEAR && !stack_empty(&p->thrown)) drop_spawn(s, p->thrown, pos, v3(0, 0.5f, 0));
    else if (p->kind == PROJ_ARROW && p->from_player == 1 && p->item != NONE16 && rng_f(&s->rng) < chance)
        drop_spawn(s, stack_make(s->c, p->item, 1, 50), pos, v3(0, 0.5f, 0));
}

/* Whom a shot, a mine or a fire is laid to: the player while they are in the world, the person once they are not
 * and for a turret's, nobody for a creature's */
static u32 shooter(const sim *s, const projectile *p) {
    if (!p->from_player) return NOBODY;
    const u32 slot = p->from_player == 1 ? person_slot(s, p->owner) : NOBODY;
    return slot < MAX_PLAYERS ? slot : BY_PERSON | p->owner;
}

static void fire_patch(sim *s, const projectile *p, vec3 pos) {
    projectile f = { .from_player = p->from_player, .owner = p->owner, .damage_type = DMG_FIRE, .kind = PROJ_FIRE, .pos = pos, .damage = p->damage,
                     .blast = p->blast, .life = 8, .item = p->item, .thrown = EMPTY_STACK };
    projectile_launch(s, &f);
    sim_emit(s, EV_EXPLOSION, pos, NONE32, p->item, p->blast * 0.5f);
    noise_by(s, pos, 30, shooter(s, p));
}

static void fire_burn(sim *s, projectile *p) {
    const u32 phase = (u32)(p - s->projectiles);
    if ((s->tick + phase) % 20) return;
    const u32 thrower = shooter(s, p);
    for (u32 i = 0; i < (u32)s->creature_top; i++) {
        const creature *c = &s->creatures[i];
        if (!alive(c)) continue;
        const vec3 d = v3_sub(c->body.pos, p->pos);
        if (d.x * d.x + d.z * d.z < p->blast * p->blast && fabsf(d.y) < 1.8f) creature_damage(s, i, p->damage / 3, DMG_FIRE, p->pos, thrower);
    }
    for (u32 i = 0; i < (u32)s->player_top; i++) {
        if (!player_active(s, i) || s->players[i].life.dead) continue;
        const vec3 d = v3_sub(s->players[i].body.pos, p->pos);
        if (d.x * d.x + d.z * d.z < p->blast * p->blast && fabsf(d.y) < 1.5f) player_damage(s, i, p->damage / 3, DMG_FIRE, p->pos, thrower, HARM_FIRE, 0);
    }
    u32 bodies[32], owners[32];
    const int n = phys_sphere(s->phys, p->pos, p->blast, BODY_BIT(BODY_PIECE), bodies, COUNT(bodies));
    for (int i = 0; i < n; i++) owners[i] = phys_get(s->phys, bodies[i])->owner;
    const blow b = { .damage = p->damage / 3, .type = DMG_FIRE, .by = p->from_player, .who = thrower, .from = p->pos };
    for (int i = 0; i < n; i++) hit_piece(s, owners[i], p->pos, &b);
}

static void mine_check(sim *s, projectile *p) {
    if (p->life > MINE_LIFE - 1.5f) return;             /* arming */
    for (int i = 0; i < s->creature_top; i++) {
        const creature *c = &s->creatures[i];
        if (!alive(c) || v3_dist(c->body.pos, p->pos) > 1.4f + s->c->creatures[c->def].radius) continue;
        p->used = 0;
        explosion(s, v3_add(p->pos, v3(0, 0.2f, 0)), p->blast, p->damage, shooter(s, p));
        return;
    }
    /* Where players fight each other a mine waits for them too, but for its layer's crew */
    for (u32 i = 0; i < (u32)s->player_top && s->rules.online && s->rules.pvp; i++) {
        if (!player_active(s, i) || s->players[i].life.dead || v3_dist(s->players[i].body.pos, p->pos) > 1.4f + PLAYER_RADIUS || !may_hurt(s, BY_PERSON | p->owner, i)) continue;
        p->used = 0;
        explosion(s, v3_add(p->pos, v3(0, 0.2f, 0)), p->blast, p->damage, shooter(s, p));
        return;
    }
}

static void projectile_move(sim *s, projectile *p) {
    p->vel.y -= p->gravity * SIM_DT;
    float left = SIM_DT;
    for (int pass = 0; pass < 4 && left > 0; pass++) {   /* several hits per tick: penetration and bounces */
        const float speed = v3_len(p->vel);
        if (speed < 1e-4f) return;
        const vec3 dir = v3_mul(p->vel, 1 / speed);
        strike h;
        const int hit = trace(s, p->pos, dir, speed * left, p->from_player, shooter(s, p), PHYS_NONE, &h);
        const vec3 back = v3_mad(h.pos, h.normal, 0.05f);
        if (!hit) { p->pos = h.pos; return; }
        left -= h.t / speed;
        const blow b = { .damage = p->damage, .penetration = p->penetration, .type = p->damage_type, .by = p->from_player, .who = shooter(s, p), .from = v3_mad(h.pos, dir, -2), .creature = p->creature };
        switch (p->kind) {
        case PROJ_GRENADE: {
            const vec3 n = h.normal;
            p->pos = back;
            p->vel = v3_mul(v3_mad(p->vel, n, -2 * v3_dot(p->vel, n)), h.kind == BODY_CREATURE ? 0.1f : 0.4f);
            if (v3_len(p->vel) < 0.8f && n.y > 0.6f) p->vel = v3(0, 0, 0);
            continue;
        }
        case PROJ_MINE:
            p->pos = back;
            if (h.normal.y > 0.5f && h.kind != BODY_CREATURE) { p->vel = v3(0, 0, 0); p->gravity = 0; return; }
            p->vel = v3(0, -1, 0);
            return;
        case PROJ_ROCKET:
            p->used = 0;
            explosion(s, back, p->blast, p->damage, shooter(s, p));
            return;
        case PROJ_MOLOTOV:
            p->used = 0;
            fire_patch(s, p, back);
            return;
        default: break;
        }
        apply_strike(s, &h, &b);
        if (h.kind == BODY_CREATURE && p->penetration > 0.5f && p->blast <= 0 && (p->kind == PROJ_BULLET || p->kind == PROJ_PLASMA)) {
            const creature_def *def = &s->c->creatures[s->creatures[h.index].def];
            p->damage *= 0.6f;
            p->penetration -= 0.25f;
            p->pos = v3_mad(h.pos, dir, def->radius * 2 + 0.05f);   /* out on the other side */
            strike wall;
            if (trace(s, h.pos, dir, def->radius * 2 + 0.05f, 0, NOBODY, PHYS_NONE, &wall) && wall.kind != BODY_PLAYER) p->pos = v3_mad(wall.pos, wall.normal, 0.02f);
            continue;
        }
        p->used = 0;
        if (p->blast > 0) explosion(s, back, p->blast, p->damage * 0.5f, shooter(s, p));
        leave_behind(s, p, back, h.kind == BODY_CREATURE ? 0.4f : 0.7f);
        return;
    }
}

static void projectiles_tick(sim *s) {
    for (int i = 0; i < s->projectile_top; i++) {
        projectile *p = &s->projectiles[i];
        if (!p->used) continue;
        p->life -= SIM_DT;
        if (p->life <= 0) {
            p->used = 0;
            if (p->kind == PROJ_GRENADE || p->kind == PROJ_ROCKET) explosion(s, p->pos, p->blast, p->damage, shooter(s, p));
            else if (p->kind == PROJ_SPEAR) leave_behind(s, p, p->pos, 1);
            continue;
        }
        if (p->kind == PROJ_FIRE) fire_burn(s, p);
        else if (p->kind == PROJ_MINE && v3_dot(p->vel, p->vel) == 0) mine_check(s, p);
        else projectile_move(s, p);
    }
}

int sim_shot_step(sim *s, u32 index) {
    if (index >= MAX_PROJECTILES || !s->projectiles[index].used) return 0;
    projectile *const p = &s->projectiles[index];
    if (p->kind != PROJ_BULLET && p->kind != PROJ_PLASMA && p->kind != PROJ_FLAME && p->kind != PROJ_ARROW && p->kind != PROJ_SPEAR) return 0;
    if (p->life <= SIM_DT) return 0;       /* its end is projectiles_tick's */
    p->life -= SIM_DT;
    projectile_move(s, p);
    return p->used;
}

/* --- turrets --- */

/* Harmless animals are left alone unless they came with a raid. */
static int hostile(const sim *s, const creature *c) { return alive(c) && (c->raid || s->c->creatures[c->def].mind != MIND_PREY); }
/* A turret's target: a creature, or where players fight each other a player who is not of its owner's crew */
static int turret_enemy(const sim *s, const piece *p, u32 target) {
    if (target < MAX_CREATURES) return hostile(s, &s->creatures[target]);
    const u32 who = target - TURRET_AT_PLAYER;
    return s->rules.online && s->rules.pvp && p->owner < MAX_PEOPLE && player_active(s, who) && !s->players[who].life.dead && !s->players[who].cheats.noclip && may_hurt(s, BY_PERSON | p->owner, who);
}

static void turret_tick(sim *s, u32 index) {
    device *d = &s->devices[index];
    if (d->piece >= MAX_PIECES) return;
    const piece *p = &s->pieces[d->piece];
    const piece_def *def = &s->c->pieces[p->def];
    d->timer = maxf(d->timer - SIM_DT, 0);
    d->active = 0;
    if (!p->used || !p->on || (def->power < 0 && d->satisfied < 0.3f)) { d->target = NONE32; return; }
    const vec3 head = v3_add(p->pos, v3(0, 1.1f, 0));
    const float range = def->range > 0 ? def->range : 30;

    if ((s->tick + index) % 15 == 0) {
        float best = range;
        d->target = NONE32;
        for (u32 i = 0; i < (u32)s->creature_top; i++) {
            const creature *c = &s->creatures[i];
            if (!hostile(s, c)) continue;
            const vec3 mid = v3_add(c->body.pos, v3(0, s->c->creatures[c->def].height * 0.6f, 0));
            const float dist = v3_dist(mid, head);
            if (dist >= best || !sees_point(s, head, mid, p->body, BODY_NONE, 0)) continue;
            best = dist;
            d->target = i;
        }
        for (u32 i = 0; i < (u32)s->player_top && s->rules.online && s->rules.pvp; i++) {
            if (!turret_enemy(s, p, TURRET_AT_PLAYER + i)) continue;
            const vec3 mid = v3_add(s->players[i].body.pos, v3(0, player_height(s, i) * 0.6f, 0));
            const float dist = v3_dist(mid, head);
            if (dist >= best || !sees_point(s, head, mid, p->body, BODY_NONE, 0)) continue;
            best = dist;
            d->target = TURRET_AT_PLAYER + i;
        }
    }
    if (d->target == NONE32 || !turret_enemy(s, p, d->target)) { d->target = NONE32; return; }
    d->active = 1;

    const int at_player = d->target >= MAX_CREATURES;
    const capsule_state *body = at_player ? &s->players[d->target - TURRET_AT_PLAYER].body : &s->creatures[d->target].body;
    const int gun = def->slots > 0;
    const float velocity = 260;
    vec3 aim = v3_add(body->pos, v3(0, (at_player ? player_height(s, d->target - TURRET_AT_PLAYER) : s->c->creatures[s->creatures[d->target].def].height) * 0.6f, 0));
    if (gun) aim = v3_mad(aim, body->vel, v3_dist(aim, head) / velocity);
    const vec3 to = v3_norm(v3_sub(aim, head));
    const float yaw = atan2f(-to.x, -to.z), pitch = asinf(clampf(to.y, -1, 1)), step = 4 * SIM_DT;
    const float turn = remainderf(yaw - d->aim_yaw, 2 * PI_F);
    d->aim_yaw = remainderf(d->aim_yaw + clampf(turn, -step, step), 2 * PI_F);
    d->aim_pitch += clampf(pitch - d->aim_pitch, -step, step);
    if (d->timer > 0 || fabsf(turn) > 0.06f || fabsf(pitch - d->aim_pitch) > 0.06f) return;

    const float slow = def->power < 0 ? 1 / clampf(d->satisfied, 0.3f, 1) : 1;
    const vec3 muzzle = v3_mad(head, to, 0.9f);
    if (!gun) {
        d->timer = slow / (def->item_rate > 0 ? def->item_rate : 2.5f);
        strike h;
        trace(s, head, to, range, 2, BY_PERSON | p->owner, p->body, &h);
        const blow b = { .damage = 14 + 7.0f * def->tier, .penetration = 0.3f, .type = DMG_ENERGY, .by = 2, .who = BY_PERSON | p->owner, .from = head };
        sim_emit(s, EV_BEAM, muzzle, d->piece, p->def, b.damage)->pos2 = h.pos;
        apply_strike(s, &h, &b);
        noise_by(s, head, def->noise, at_player ? d->target - TURRET_AT_PLAYER : NOBODY);    /* whoever draws its fire made the noise */
        return;
    }
    if (d->container >= MAX_CONTAINERS || !s->containers[d->container].used) return;
    container *box_ = &s->containers[d->container];
    for (int i = 0; i < box_->slots; i++) {
        const item_stack *st = &box_->slot[i];
        if (stack_empty(st) || def_of(s, st)->kind != ITEM_AMMO) continue;
        const int item = st->item;
        const item_def *ammo = &s->c->items[item];
        d->timer = slow / (def->item_rate > 0 ? def->item_rate : 5);
        slots_take(box_->slot, box_->slots, item, 1);
        const vec3 side = v3(rng_range(&s->rng, -0.012f, 0.012f), rng_range(&s->rng, -0.012f, 0.012f), rng_range(&s->rng, -0.012f, 0.012f));
        const projectile shot = { .from_player = 2, .owner = p->owner, .damage_type = DMG_BULLET, .kind = PROJ_BULLET, .pos = muzzle, .vel = v3_mul(v3_norm(v3_add(to, side)), velocity),
                                  .damage = 12 + 5.0f * def->tier + ammo->stats.v[STAT_damage], .penetration = ammo->stats.v[STAT_penetration],
                                  .blast = ammo->stats.v[STAT_blast], .life = range * 1.3f / velocity, .item = (u16)item, .thrown = EMPTY_STACK };
        projectile_launch(s, &shot);
        sim_emit(s, EV_SHOT, muzzle, d->piece, (u16)item, def->noise)->pos2 = aim;
        noise_by(s, head, def->noise, at_player ? d->target - TURRET_AT_PLAYER : NOBODY);
        return;
    }
    d->timer = 1;
    sim_emit(s, EV_DRY_FIRE, head, d->piece, p->def, 0);
}

/* Spikes hurt whatever walks into them, and wear out doing so. The one piece that has to be known by name. */
static void spikes_tick(sim *s) {
    for (u32 i = (u32)(s->tick % 20); i < (u32)s->creature_top; i += 20) {
        const creature *c = &s->creatures[i];
        if (!alive(c) || s->c->creatures[c->def].flying) continue;
        u32 bodies[8];
        const int n = phys_sphere(s->phys, v3_add(c->body.pos, v3(0, 0.4f, 0)), s->c->creatures[c->def].radius + 0.25f, BODY_BIT(BODY_PIECE), bodies, COUNT(bodies));
        for (int k = 0; k < n; k++) {
            const u32 owner = phys_get(s->phys, bodies[k])->owner;
            const piece_def *def = &s->c->pieces[s->pieces[owner].def];
            if (def->category != 5 || def->device != DEVICE_NONE || strcmp(def->id, "spike_trap")) continue;
            creature_damage(s, i, 14, DMG_PIERCE, s->pieces[owner].pos, NOBODY);
            piece_damage(s, owner, 6, DMG_BLUNT, NOBODY);
            break;
        }
    }
    /* Where players fight each other they hurt those too, but for the crew of whoever set them */
    for (u32 i = (u32)(s->tick % 20); i < (u32)s->player_top && s->rules.online && s->rules.pvp; i += 20) {
        if (!player_active(s, i) || s->players[i].life.dead || s->players[i].cheats.noclip) continue;
        u32 bodies[8];
        const int n = phys_sphere(s->phys, v3_add(s->players[i].body.pos, v3(0, 0.4f, 0)), PLAYER_RADIUS + 0.25f, BODY_BIT(BODY_PIECE), bodies, COUNT(bodies));
        for (int k = 0; k < n; k++) {
            const u32 trap = phys_get(s->phys, bodies[k])->owner;
            const piece_def *def = &s->c->pieces[s->pieces[trap].def];
            if (def->category != 5 || def->device != DEVICE_NONE || strcmp(def->id, "spike_trap") || !may_hurt(s, BY_PERSON | s->pieces[trap].owner, i)) continue;
            player_damage(s, i, 14, DMG_PIERCE, s->pieces[trap].pos, BY_PERSON | s->pieces[trap].owner, HARM_TRAP, 0);
            piece_damage(s, trap, 6, DMG_BLUNT, NOBODY);
            break;
        }
    }
}

static void defences_tick(sim *s) {
    spikes_tick(s);
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        if (!d->used) continue;
        if (d->kind == DEVICE_TURRET) turret_tick(s, (u32)i);
        else if (d->kind == DEVICE_SHIELD) d->timer = maxf(d->timer - SHIELD_RECOVERY * clampf(d->satisfied, 0, 1) * SIM_DT, 0);
    }
}

/* --- the player's weapon --- */

static void weapon_wear(sim *s, u32 who, item_stack *st, int dmg) {
    if (stack_empty(st) || def_of(s, st)->stats.v[STAT_durability] <= 0) return;
    if (st->durability > dmg) { st->durability = (u16)(st->durability - dmg); return; }
    sim_emit_to(s, who, EV_ITEM_BROKE, player_eye(s, who), NONE32, st->item, 0);
    if (st->count > 1) { st->count--; st->durability = (u16)def_of(s, st)->stats.v[STAT_durability]; }
    else *st = EMPTY_STACK;
}

static int magazine_size(const item_stats *w) {
    if (w->v[STAT_magazine] >= 1) return mini((int)w->v[STAT_magazine], 65535);
    return w->v[STAT_energy_use] > 0 ? 100 : 0;
}
static int shot_cost(const item_stats *w) { return w->v[STAT_energy_use] > 0 ? maxi(1, (int)lroundf(w->v[STAT_energy_use])) : 1; }

/* Bows are nocked by hand: only weapons with a reload time have a magazine. */
static void weapon_stats(const sim *s, const item_stack *st, item_stats *w) {
    stack_stats(s->c, st, w);
    if (def_of(s, st)->attack == ATTACK_BOW && w->v[STAT_reload] <= 0) w->v[STAT_magazine] = 0;
}

/* Bag slot of the smallest spare cell, or -1 */
static int spare_cell(const sim *s, u32 who) {
    int best = -1;
    for (int i = 0; i < BAG_SLOTS; i++) {
        const item_stack *b = &s->players[who].bag[i];
        if (stack_empty(b) || def_of(s, b)->kind != ITEM_PART || def_of(s, b)->part != PART_CELL) continue;
        if (best < 0 || def_of(s, b)->stats.v[STAT_magazine] < def_of(s, &s->players[who].bag[best])->stats.v[STAT_magazine]) best = i;
    }
    return best;
}

static int ammo_left(const sim *s, u32 who, u16 item) { return item == NONE16 ? 0 : slots_count(s->players[who].bag, BAG_SLOTS, item); }

static int reload_begin(sim *s, u32 who) {
    player *p = &s->players[who];
    const item_stack *st = &p->bag[p->hotbar % HOTBAR];
    if (p->reload > 0 || stack_empty(st)) return 0;
    item_stats w;
    weapon_stats(s, st, &w);
    const item_def *def = def_of(s, st);
    const int ready = def->ammo != NONE16 ? ammo_left(s, who, def->ammo) > 0 : w.v[STAT_energy_use] > 0 && spare_cell(s, who) >= 0;
    if (st->charge >= magazine_size(&w) || !ready) return 0;
    p->reload = (w.v[STAT_reload] > 0 ? w.v[STAT_reload] : 2) * (1 - 0.25f * combat_skill(s, who));
    sim_emit_by(s, who, EV_RELOAD, player_eye(s, who), NONE32, st->item, p->reload);
    player_do(s, who, DOING_RELOAD, 0, p->reload);
    return 1;
}

static void reload_finish(sim *s, u32 who, item_stack *st, const item_stats *w) {
    const u16 ammo = def_of(s, st)->ammo;
    const int size = magazine_size(w), need = size - st->charge;
    if (need <= 0) return;
    if (ammo == NONE16) {
        const int cell = w->v[STAT_energy_use] > 0 ? spare_cell(s, who) : -1;
        if (cell < 0) return;
        item_stack *from = &s->players[who].bag[cell];
        const float holds = def_of(s, from)->stats.v[STAT_magazine];
        st->charge = (u16)mini(size, st->charge + (holds >= 1 ? (int)holds : size));
        if (--from->count == 0) *from = EMPTY_STACK;
    } else if (w->v[STAT_energy_use] > 0) { if (slots_take(s->players[who].bag, BAG_SLOTS, ammo, 1)) st->charge = (u16)size; }
    else st->charge = (u16)(st->charge + slots_take(s->players[who].bag, BAG_SLOTS, ammo, need));
}

void combat_command(sim *s, u32 who, const sim_cmd *cmd) {
    if (cmd->kind == CMD_RELOAD && !s->players[who].life.dead && !s->players[who].life.sleeping) reload_begin(s, who);
}

static vec3 aim_dir(const sim *s, u32 who) {
    const player *p = &s->players[who];
    return look_dir(p->yaw + p->recoil_yaw, clampf(p->pitch + p->recoil_pitch, -1.55f, 1.55f));
}

static vec3 spread_dir(sim *s, vec3 dir, float angle) {
    const vec3 right = v3_norm(v3_cross(dir, fabsf(dir.y) > 0.99f ? v3(1, 0, 0) : v3(0, 1, 0))), up = v3_cross(right, dir);
    const float r = angle * sqrtf(rng_f(&s->rng)), a = rng_range(&s->rng, 0, 2 * PI_F);
    return v3_norm(v3_mad(v3_mad(dir, right, r * cosf(a)), up, r * sinf(a)));
}

static float spread_now(const sim *s, u32 who, const item_stats *w, const sim_input *in) {
    const player *p = &s->players[who];
    const float speed = sqrtf(p->body.vel.x * p->body.vel.x + p->body.vel.z * p->body.vel.z);
    return w->v[STAT_spread] * DEG * (1 + speed * 0.25f) * (in->aim ? 0.35f : 1) * (p->crouching ? 0.75f : 1) * (p->body.grounded ? 1 : 1.8f) * (1 - 0.4f * combat_skill(s, who));
}

static float weapon_damage(const sim *s, u32 who, const item_stats *w) { return w->v[STAT_damage] * (1 + 0.25f * combat_skill(s, who)); }

/* Everything a pull of the trigger does besides the shot itself */
static void after_shot(sim *s, u32 who, item_stack *st, const item_stats *w, const sim_input *in, vec3 dir) {
    player *p = &s->players[who];
    const float kick = w->v[STAT_recoil] * DEG * (1 - 0.3f * combat_skill(s, who)) * (in->aim ? 0.8f : 1) * (p->crouching ? 0.8f : 1);
    p->recoil_pitch = minf(p->recoil_pitch + kick, 0.35f);
    p->recoil_yaw = clampf(p->recoil_yaw + kick * rng_range(&s->rng, -0.4f, 0.4f), -0.2f, 0.2f);
    p->swing = 1 / maxf(w->v[STAT_rate], 0.2f);
    sim_emit_by(s, who, EV_SHOT, player_eye(s, who), NONE32, st->item, w->v[STAT_noise])->pos2 = v3_mad(player_eye(s, who), dir, 2);
    noise_by(s, p->body.pos, w->v[STAT_noise], who);
    skill_gain(s, who, SKILL_COMBAT, 0.02f);
    weapon_wear(s, who, st, 1);
}

static void dry_fire(sim *s, u32 who, const item_stack *st) {
    s->players[who].swing = 0.4f;
    if (!reload_begin(s, who)) sim_emit_by(s, who, EV_DRY_FIRE, player_eye(s, who), NONE32, st->item, 0);
}

static projectile make_shot(const sim *s, u32 who, const item_def *def, const item_stats *w) {
    const item_def *ammo = def->ammo != NONE16 ? &s->c->items[def->ammo] : 0;
    const float velocity = w->v[STAT_velocity] > 0 ? w->v[STAT_velocity] : 300, range = w->v[STAT_range] > 0 ? w->v[STAT_range] : 100;
    projectile p = { .from_player = 1, .owner = (u16)person_of(s, who), .damage_type = def->damage_type < DMG_COUNT ? def->damage_type : DMG_BULLET, .kind = PROJ_BULLET, .pos = player_eye(s, who),
                     .damage = weapon_damage(s, who, w), .penetration = w->v[STAT_penetration], .blast = w->v[STAT_blast],
                     .life = range / velocity, .gravity = GRAVITY, .item = def->ammo, .thrown = EMPTY_STACK };
    if (ammo && ammo->kind == ITEM_AMMO && w->v[STAT_energy_use] <= 0) {
        p.damage += ammo->stats.v[STAT_damage];
        p.penetration += ammo->stats.v[STAT_penetration];
        p.blast = maxf(p.blast, ammo->stats.v[STAT_blast]);
    }
    return p;
}

static void gun_fire(sim *s, u32 who, item_stack *st, const item_stats *w, const sim_input *in) {
    const int cost = shot_cost(w);
    if (magazine_size(w) > 0) {
        if (st->charge < cost) { dry_fire(s, who, st); return; }
        st->charge = (u16)(st->charge - cost);
    } else if (def_of(s, st)->ammo != NONE16 && !slots_take(s->players[who].bag, BAG_SLOTS, def_of(s, st)->ammo, 1)) { dry_fire(s, who, st); return; }
    projectile shot = make_shot(s, who, def_of(s, st), w);
    const float velocity = w->v[STAT_velocity] > 0 ? w->v[STAT_velocity] : 300;
    if (shot.damage_type == DMG_EXPLOSIVE) { shot.kind = PROJ_ROCKET; shot.blast = maxf(shot.blast, 1.5f); shot.life = maxf(shot.life, 0.5f); }
    else if (shot.damage_type == DMG_FIRE) { shot.kind = PROJ_FLAME; shot.gravity = 2; }
    else if (shot.damage_type == DMG_ENERGY || shot.damage_type == DMG_SHOCK) { shot.kind = PROJ_PLASMA; shot.gravity = 0; }
    const vec3 dir = aim_dir(s, who);
    const float spread = spread_now(s, who, w, in);
    const int pellets = clampi((int)w->v[STAT_pellets], 1, 24);
    for (int i = 0; i < pellets; i++) {
        shot.vel = v3_mul(spread_dir(s, dir, spread), velocity);
        projectile_launch(s, &shot);
    }
    after_shot(s, who, st, w, in, dir);
}

/* Beams hit at once. player.draw is minus the weapon's heat (0..-1), at -1 it shuts down for a while. */
static void beam_fire(sim *s, u32 who, item_stack *st, const item_stats *w, const sim_input *in) {
    player *p = &s->players[who];
    const int cost = shot_cost(w);
    if (st->charge < cost) { dry_fire(s, who, st); return; }
    st->charge = (u16)(st->charge - cost);
    const item_def *def = def_of(s, st);
    const float heat_resist = st->material < s->c->material_count ? s->c->materials[st->material].heat_resist : 5;
    const damage_type type = def->damage_type < DMG_COUNT ? def->damage_type : DMG_ENERGY;
    const vec3 eye = player_eye(s, who), dir = spread_dir(s, aim_dir(s, who), spread_now(s, who, w, in));
    const float range = w->v[STAT_range] > 0 ? w->v[STAT_range] : 60;
    const u16 item = st->item;
    strike h;
    trace(s, eye, dir, range, 1, who, PHYS_NONE, &h);
    blow b = { .damage = weapon_damage(s, who, w), .penetration = w->v[STAT_penetration], .type = type, .by = 1, .who = who, .from = eye };
    sim_emit_by(s, who, EV_BEAM, eye, NONE32, item, b.damage)->pos2 = h.pos;
    apply_strike(s, &h, &b);
    if (type == DMG_SHOCK && h.kind == BODY_CREATURE) {   /* arcs over to two more nearby */
        vec3 at = h.pos;
        u32 last = h.index;
        for (int jump = 0; jump < 2; jump++) {
            u32 next = NONE32;
            float best = 6;
            for (u32 i = 0; i < (u32)s->creature_top; i++) {
                if (i == last || i == h.index || !alive(&s->creatures[i])) continue;
                const vec3 mid = v3_add(s->creatures[i].body.pos, v3(0, s->c->creatures[s->creatures[i].def].height * 0.5f, 0));
                const float d = v3_dist(mid, at);
                if (d < best && sees_point(s, at, mid, PHYS_NONE, BODY_NONE, 0)) { best = d; next = i; }
            }
            if (next == NONE32) break;
            const vec3 mid = v3_add(s->creatures[next].body.pos, v3(0, s->c->creatures[s->creatures[next].def].height * 0.5f, 0));
            sim_emit_by(s, who, EV_BEAM, at, NONE32, item, b.damage * 0.5f)->pos2 = mid;
            b.damage *= 0.5f;
            b.from = at;
            const strike arc = { BODY_CREATURE, next, best, mid, v3(0, 1, 0) };
            apply_strike(s, &arc, &b);
            at = mid;
            last = next;
        }
    }
    p->draw = minf(p->draw, 0) - 0.45f * (1.5f - 0.1f * clampf(heat_resist, 0, 10)) / maxf(w->v[STAT_rate], 0.2f);
    after_shot(s, who, st, w, in, dir);
    if (p->draw <= -1) {
        p->draw = -1;
        p->swing = 2;
        sim_emit_by(s, who, EV_DRY_FIRE, eye, NONE32, item, 1);
    }
}

static void bow_release(sim *s, u32 who, item_stack *st, const item_stats *w, const sim_input *in, float draw) {
    projectile shot = make_shot(s, who, def_of(s, st), w);
    shot.kind = PROJ_ARROW;
    shot.life = 8;
    shot.damage *= lerpf(0.35f, 1, draw);
    const float velocity = (w->v[STAT_velocity] > 0 ? w->v[STAT_velocity] : 50) * lerpf(0.45f, 1, draw);
    const vec3 dir = aim_dir(s, who);
    shot.vel = v3_mul(spread_dir(s, dir, spread_now(s, who, w, in) * (2 - draw)), velocity);
    projectile_launch(s, &shot);
    after_shot(s, who, st, w, in, dir);
}

/* Blows are numbered within their row, beginning anew after a pause. A screen has a few swings and takes them in turn by
   this number, so that all show the same one. 252 has every small count as a divisor: the turn goes on over the end. */
static u32 blow_number(sim *s, u32 who) {
    player *const p = &s->players[who];
    p->blow = s->tick < p->blow_until ? (u8)((p->blow + 1) % 252) : 0;
    p->blow_until = s->tick + (u64)(BLOW_ROW * SIM_HZ);
    return p->blow;
}

static void throw_item(sim *s, u32 who, item_stack *st, const item_stats *w, const sim_input *in, float draw) {
    const item_def *def = def_of(s, st);
    projectile shot = make_shot(s, who, def, w);
    const float velocity = w->v[STAT_velocity] * lerpf(0.5f, 1, draw);
    const vec3 dir = aim_dir(s, who);
    shot.item = st->item;
    if (shot.blast > 0) {
        shot.kind = def->damage_type == DMG_FIRE ? PROJ_MOLOTOV : w->v[STAT_velocity] < 5 ? PROJ_MINE : PROJ_GRENADE;
        shot.life = shot.kind == PROJ_MINE ? MINE_LIFE : shot.kind == PROJ_GRENADE ? 2.5f : 15;
        shot.vel = v3_add(v3_mul(dir, maxf(velocity, 1.5f)), v3(0, 1, 0));
    } else {
        shot.kind = PROJ_SPEAR;
        shot.life = 10;
        shot.damage *= lerpf(0.7f, 1.5f, draw);
        shot.vel = v3_mul(spread_dir(s, dir, spread_now(s, who, w, in)), velocity);
        shot.thrown = *st;
        shot.thrown.count = 1;
        weapon_wear(s, who, &shot.thrown, 2);
    }
    if (!projectile_launch(s, &shot)) return;
    sim_emit_by(s, who, EV_SWING, player_eye(s, who), blow_number(s, who), st->item, 1);
    s->players[who].swing = 1 / maxf(w->v[STAT_rate], 0.5f);
    skill_gain(s, who, SKILL_COMBAT, 0.05f);
    if (--st->count == 0) *st = EMPTY_STACK;
}

/* A tool without a charge is a poor one */
static void tool_flat(item_stats *w) { for (int k = STAT_chop; k <= STAT_hammer; k++) w->v[k] *= 0.25f; }

/* What a blow meets. A short arc: the closest creature in front, else whatever is straight ahead. */
static void melee_find(const sim *s, u32 who, float reach, strike *h) {
    const player *p = &s->players[who];
    const vec3 eye = player_eye(s, who), dir = look_dir(p->yaw, p->pitch);
    trace(s, eye, dir, reach, 1, who, PHYS_NONE, h);
    if (h->kind != BODY_CREATURE) {
        float best = reach;
        for (u32 i = 0; i < (u32)s->creature_top; i++) {
            const creature *c = &s->creatures[i];
            if (!alive(c)) continue;
            const creature_def *def = &s->c->creatures[c->def];
            /* What reaches out with its head can be hit on the head */
            const vec3 ahead = look_dir(c->yaw, 0), off = v3_sub(eye, c->body.pos);
            vec3 at = v3_mad(c->body.pos, ahead, clampf(v3_dot(off, ahead), 0, maxf(def->length - def->radius, 0)));
            at.y = clampf(eye.y + dir.y * reach * 0.5f, at.y, at.y + def->height);
            const vec3 to = v3_sub(at, eye);
            const float d = maxf(v3_len(to) - def->radius, 0);
            if (d >= best || v3_dot(v3_norm(to), dir) < 0.75f || !sees_point(s, eye, at, PHYS_NONE, BODY_NONE, 0)) continue;
            best = d;
            *h = (strike){ BODY_CREATURE, i, d, at, v3_mul(dir, -1) };
        }
    }
    float at_plant;
    const int plant = h->kind == BODY_CREATURE ? -1 : node_soft_hit(s, eye, dir, h->t, &at_plant);
    if (plant >= 0) *h = (strike){ BODY_NODE, (u32)plant, at_plant, v3_mad(eye, dir, at_plant), v3_mul(dir, -1) };
}

static void melee_strike(sim *s, u32 who, item_stack *st, item_stats *w, damage_type type) {
    player *p = &s->players[who];
    const float reach = w->v[STAT_reach];
    blow b = { .damage = weapon_damage(s, who, w), .penetration = w->v[STAT_penetration], .type = type, .by = 1, .who = who, .from = p->body.pos, .tool = w };
    if (w->v[STAT_energy_use] > 0) {
        const int cost = shot_cost(w);
        if (st->charge >= cost) st->charge = (u16)(st->charge - cost);
        else { b.damage *= 0.4f; tool_flat(w); }
    }
    if (p->life.stamina < 5) b.damage *= 0.7f;

    strike h;
    melee_find(s, who, reach, &h);
    if (h.kind == BODY_NONE) return;
    const u16 held = st->item;
    apply_strike(s, &h, &b);
    noise_by(s, p->body.pos, maxf(h.kind == BODY_CREATURE ? 8 : 14, w->v[STAT_noise]), who);
    if (held == st->item)        /* harvesting with bare hands may just have filled the slot */
        weapon_wear(s, who, st, h.kind == BODY_PIECE || h.kind == BODY_TERRAIN || h.kind == BODY_PROP ? 2 : 1);
}

static void melee_tick(sim *s, u32 who, item_stack *st, item_stats *w, damage_type type, float before, int attack) {
    player *p = &s->players[who];
    const float period = 1 / maxf(w->v[STAT_rate], 0.3f), contact = period - minf(period * 0.3f, 0.25f);
    if (before > contact && p->swing <= contact) melee_strike(s, who, st, w, type);
    if (!attack || p->swing > 0) return;
    p->swing = period * (p->life.stamina < 5 ? 1.4f : 1);
    p->life.stamina = maxf(p->life.stamina - (2.5f + 0.5f * w->v[STAT_weight]) * content_effort(s->c), 0);
    sim_emit_by(s, who, EV_SWING, player_eye(s, who), blow_number(s, who), st->item, 0);
}

/* What the hand does with what it holds, nothing for bare hands */
static attack_kind hand_attack(const sim *s, const item_stack *st, item_stats *w, damage_type *type) {
    const item_def *def = stack_empty(st) ? 0 : def_of(s, st);
    attack_kind attack = ATTACK_MELEE;
    *type = DMG_BLUNT;
    *w = (item_stats){ 0 };
    if (def && (def->attack != ATTACK_NONE || def->kind == ITEM_TOOL)) {
        weapon_stats(s, st, w);
        if (def->attack != ATTACK_NONE) attack = def->attack;
        if (def->damage_type < DMG_COUNT) *type = def->damage_type;
        if (attack == ATTACK_THROW && def->ammo != NONE16) attack = ATTACK_BOW;    /* slings */
        w->v[STAT_reach] = maxf(w->v[STAT_reach], attack == ATTACK_MELEE ? HAND_REACH : 0);
        w->v[STAT_damage] = maxf(w->v[STAT_damage], 2);
    } else {
        w->v[STAT_damage] = 5; w->v[STAT_rate] = HAND_RATE; w->v[STAT_reach] = HAND_REACH;
        w->v[STAT_chop] = w->v[STAT_mine] = 0.3f; w->v[STAT_cut] = w->v[STAT_dig] = 0.5f;
    }
    return attack;
}

int blow_look(const sim *s, u32 who, item_stats *w, sim_target *meets) {
    const item_stack *const st = &s->players[who].bag[s->players[who].hotbar % HOTBAR];
    damage_type type;
    const attack_kind attack = hand_attack(s, st, w, &type);
    *meets = (sim_target){ .kind = BODY_NONE, .index = NONE32 };
    if ((attack != ATTACK_MELEE && attack != ATTACK_THROW) || (attack == ATTACK_THROW && w->v[STAT_blast] > 0) || w->v[STAT_reach] <= 0) return 0;
    if (w->v[STAT_energy_use] > 0 && st->charge < shot_cost(w)) tool_flat(w);
    strike h;
    melee_find(s, who, w->v[STAT_reach], &h);
    if (h.kind != BODY_NONE) *meets = (sim_target){ h.kind, h.index, h.pos, h.normal, h.t };
    return 1;
}

static void weapon_use(sim *s, u32 who, const sim_input *in) {
    player *p = &s->players[who];
    item_stack *st = &p->bag[p->hotbar % HOTBAR];
    const item_def *def = stack_empty(st) ? 0 : def_of(s, st);
    const float before = p->swing;
    p->swing = maxf(p->swing - SIM_DT, 0);
    if (p->draw < 0) p->draw = minf(p->draw + 0.35f * SIM_DT, 0);

    item_stats w;
    damage_type type;
    const attack_kind attack = hand_attack(s, st, &w, &type);

    if (p->reload > 0) {
        if (magazine_size(&w) == 0) p->reload = 0;                   /* another item is in the hand now */
        else if ((p->reload -= SIM_DT) <= 0) { p->reload = 0; reload_finish(s, who, st, &w); }
        else { p->draw = minf(p->draw, 0); return; }
    }

    switch (attack) {
    case ATTACK_GUN:
        p->draw = minf(p->draw, 0);
        if (in->attack && p->swing <= 0) gun_fire(s, who, st, &w, in);
        break;
    case ATTACK_BEAM:
        p->draw = minf(p->draw, 0);
        if (in->attack && p->swing <= 0) beam_fire(s, who, st, &w, in);
        break;
    case ATTACK_BOW:
        p->draw = maxf(p->draw, 0);
        if (magazine_size(&w) > 0) {                                 /* crossbow: loaded, shoots at once */
            if (!in->attack || p->swing > 0) break;
            if (!st->charge) { dry_fire(s, who, st); break; }
            st->charge--;
            bow_release(s, who, st, &w, in, 1);
        } else if (in->attack && p->swing <= 0) {
            if (p->draw == 0 && !ammo_left(s, who, def->ammo)) { dry_fire(s, who, st); break; }
            p->draw = minf(p->draw + maxf(w.v[STAT_rate], 0.3f) * SIM_DT, 1);
        } else if (p->draw > 0) {
            const float draw = p->draw;
            p->draw = 0;
            if (draw > 0.2f && slots_take(p->bag, BAG_SLOTS, def->ammo, 1)) bow_release(s, who, st, &w, in, draw);
        }
        break;
    default: {
        /* Any long stabbing weapon can be thrown: aim, hold, let go */
        const int spear = attack == ATTACK_MELEE && type == DMG_PIERCE && def && def->kind == ITEM_WEAPON && w.v[STAT_reach] >= 2.5f;
        const int throwable = w.v[STAT_velocity] > 0 || attack == ATTACK_THROW || spear;
        const int explosive = attack == ATTACK_THROW && w.v[STAT_blast] > 0;
        p->draw = maxf(p->draw, 0);
        if (explosive) {
            if (in->attack && p->swing <= 0) throw_item(s, who, st, &w, in, 1);
        } else if (throwable && (in->aim || w.v[STAT_reach] <= 0 || p->draw > 0)) {
            if (w.v[STAT_velocity] <= 0) w.v[STAT_velocity] = 20;
            if (in->attack && p->swing <= 0) p->draw = minf(p->draw + 1.6f * SIM_DT, 1);
            else if (p->draw > 0) {
                const float draw = p->draw;
                p->draw = 0;
                if (draw > 0.15f) throw_item(s, who, st, &w, in, draw);
            }
        } else {
            melee_tick(s, who, st, &w, type, before, in->attack);
        }
        break;
    }
    }
}

void combat_tick(sim *s) {
    while (s->projectile_top > 0 && !s->projectiles[s->projectile_top - 1].used) s->projectile_top--;
    projectiles_tick(s);
    defences_tick(s);
}

void weapon_tick(sim *s, u32 who, const sim_input *in) {
    player *p = &s->players[who];
    const float settle = 1 - 7 * SIM_DT;
    p->recoil_pitch *= settle;
    p->recoil_yaw *= settle;
    if (p->life.dead || p->life.sleeping) { p->draw = p->reload = p->swing = 0; return; }
    weapon_use(s, who, in);
}
