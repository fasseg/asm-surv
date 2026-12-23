/* What a body is seen doing beside moving and fighting: emotes, eating, reaching down, working, sitting, lying.
 * For show. No rule asks for it, with one exception: who sits or lies stays put until they move, act or are hurt.
 * Written against people who would use a chair or a bed for more than resting:
 * - a seat is taken only by the way a body could walk to it, and only from two steps away: not through walls, bars or
 *   windows, not across anything that a body would not fit through;
 * - getting up puts the body back exactly where it stood. If that place is no longer in the open (a wall was built, a
 *   door shut), it stays beside the seat. So nobody ever gets anywhere by sitting down;
 * - after getting up no seat and no bed takes the body for a while, so that nobody jumps to and fro under fire;
 * - the body that is hit is as large as ever, the chair gives no cover against blasts, armour and damage are the same. */
#include "sim/sim.h"

#define SEAT_REACH 2.0f              /* metres to the middle of the seat, along the ground */
#define BED_REACH 5.0f               /* as far as a bed is used from (player.c) */
enum { SEAT_PAUSE = 2 * SIM_HZ, LOOK_SEED = 0x100c };

static float flat_dist(vec3 a, vec3 b) { const float x = a.x - b.x, z = a.z - b.z; return sqrtf(x * x + z * z); }

u32 sim_look_of(const u8 id[32]) {
    const u64 h = hash_bytes(id, 32, LOOK_SEED);
    return look_make(look_of(hash_u32((u32)(h ^ h >> 32))));       /* only what shows is kept */
}

int piece_is_seat(const content *c, u32 def) { return def < (u32)c->piece_count && !strcmp(c->pieces[def].id, "chair"); }

int player_rests(const player *p) { return p->doing == DOING_SIT || p->doing == DOING_LIE || (p->doing == DOING_EMOTE && p->doing_arg == EMOTE_SIT); }
static int on_piece(const player *p) { return p->doing == DOING_SIT || (p->doing == DOING_LIE && p->doing_arg); }

static void set(sim *s, player *p, doing_kind what, u32 arg, float seconds) {
    p->doing = (u8)what; p->doing_arg = (u8)arg;
    p->doing_since = s->tick;
    p->doing_until = seconds > 0 ? s->tick + (u64)maxi((int)(seconds * SIM_HZ + 0.5f), 1) : 0;
    p->seat = 0;
    p->seat_yaw = p->yaw;
}
static void stop(player *p) { p->doing = p->doing_arg = 0; p->seat = 0; p->doing_until = 0; }

void player_do(sim *s, u32 who, doing_kind what, u32 arg, float seconds) {
    player *const p = &s->players[who];
    if (!p->life.dead && !p->life.sleeping && !player_rests(p)) set(s, p, what, arg, seconds);     /* who sits eats sitting */
}

/* --- seats and beds --- */

/* Where the body goes: a chair is sat on from its foot, a bed is lain on. -1: no such piece */
static int seat_place(const sim *s, u32 i, vec3 *at, float *yaw) {
    if (i >= (u32)s->piece_top || !s->pieces[i].used || s->pieces[i].def >= s->c->piece_count) return -1;
    const piece *const q = &s->pieces[i];
    const piece_def *const d = &s->c->pieces[q->def];
    const int bed = d->device == DEVICE_BED;
    if (!bed && !piece_is_seat(s->c, q->def)) return -1;
    float top = 0;
    if (bed && d->model < s->c->model_count && s->c->models[d->model].box_count) {
        const box *const b = &s->c->boxes[s->c->models[d->model].box_first];
        top = maxf(b->center.y + b->half.y - 0.05f, 0);                       /* the mattress gives */
    }
    *at = v3_add(q->pos, v3(0, top, 0));
    *yaw = q->yaw + (bed ? 0 : PI_F);              /* the head end of a bed is at -z, the back of a chair as well */
    if (*yaw > PI_F) *yaw -= 2 * PI_F;
    return 0;
}

/* Could a body walk that way, a few steps on one floor? Nine lines from knee to head; the seat itself does not count */
static int way_clear(const sim *s, vec3 from, vec3 to, u32 seat_body) {
    static const float heights[3] = { 0.5f, 1.0f, 1.6f };
    const vec3 d = v3_sub(to, from);
    const float l = v3_len(d);
    if (l < 0.05f) return 1;
    const vec3 dir = v3_mul(d, 1 / l), side = v3(-dir.z * 0.2f, 0, dir.x * 0.2f);
    for (int h = 0; h < 3; h++)
        for (int k = -1; k <= 1; k++) {
            ray_hit hit;
            if (phys_raycast(s->phys, v3_add(v3_mad(from, side, (float)k), v3(0, heights[h], 0)), dir, l, BODY_SOLID, seat_body, &hit)) return 0;
        }
    return 1;
}
static int room_for(const sim *s, vec3 feet) {
    u32 body[1];
    for (int k = 0; k < 2; k++) if (phys_sphere(s->phys, v3_add(feet, v3(0, k ? 1.45f : 0.8f, 0)), 0.28f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), body, 1)) return 0;
    return 1;
}
/* The way to a seat runs at the height the body stands on */
static int reachable(const sim *s, vec3 feet, vec3 seat, float reach, u32 seat_body) {
    return fabsf(seat.y - feet.y) < 1.2f && flat_dist(seat, feet) <= reach && way_clear(s, feet, v3(seat.x, feet.y, seat.z), seat_body);
}

/* The way to a bed runs to its foot, up or down the slope it lies on: whoever may use it gets into it */
static int bed_near(const sim *s, vec3 feet, vec3 bed, u32 bed_body) {
    return fabsf(bed.y - feet.y) < 1.5f && flat_dist(bed, feet) <= BED_REACH && way_clear(s, feet, bed, bed_body);
}

static void take_place(sim *s, player *p, doing_kind what, u32 arg, u32 i, vec3 at, float yaw) {
    set(s, p, what, arg, 0);
    p->seat = i + 1;
    p->stood = p->body.pos;
    p->seat_yaw = yaw;
    p->body.pos = at;
    p->body.vel = v3(0, 0, 0);
    p->body.grounded = 1;
    p->crouching = p->sprinting = 0;
    p->fall_speed = 0;
}

void player_rise(sim *s, u32 who) {
    player *const p = &s->players[who];
    const u32 seat = p->seat;
    const int seated = on_piece(p);
    const vec3 here = p->body.pos;
    stop(p);
    if (!seated || p->life.dead) return;
    p->seat_pause = s->tick + SEAT_PAUSE;
    vec3 at; float yaw;
    /* Somewhere else by now: a door swept him aside, the console took him away. There he stays */
    if (seat && !seat_place(s, seat - 1, &at, &yaw) && v3_dist(at, here) > 0.3f) return;
    const u32 body = seat && seat <= (u32)s->piece_top ? s->pieces[seat - 1].body : PHYS_NONE;
    const vec3 from = v3(here.x, p->stood.y, here.z);
    for (int i = 0; i < 17; i++) {
        /* back where he stood, else the nearest place around the seat, on that side first */
        const float r = i <= 8 ? 0.75f : 1.2f, a = atan2f(p->stood.x - here.x, p->stood.z - here.z) + (float)((i & 1 ? i : -i) / 2) * PI_F / 4;
        const vec3 to = i ? v3(here.x + sinf(a) * r, p->stood.y, here.z + cosf(a) * r) : p->stood;
        if (!way_clear(s, from, to, body) || !room_for(s, to)) continue;
        p->body.pos = to;
        break;
    }
    p->body.vel = v3(0, 0, 0);
}

void player_sit(sim *s, u32 who, u32 i) {
    player *const p = &s->players[who];
    vec3 at; float yaw;
    if (on_piece(p)) { player_rise(s, who); return; }              /* the same key gets up again */
    if (p->life.dead || p->life.sleeping || p->cheats.noclip || s->tick < p->seat_pause || seat_place(s, i, &at, &yaw)) return;
    for (u32 k = 0; k < (u32)s->player_top; k++) if (k != who && player_active(s, k) && s->players[k].seat == i + 1) { sim_message(s, who, "Somebody sits there"); return; }
    if (!p->body.grounded || p->in_water) return;
    if (!reachable(s, p->body.pos, at, SEAT_REACH, s->pieces[i].body)) { sim_message(s, who, "Step up to it first"); return; }
    take_place(s, p, DOING_SIT, 0, i, at, yaw);
}

/* Asleep: in the bed when it is at hand, else on the spot, which is no less a sleep */
void player_lie(sim *s, u32 who) {
    player *const p = &s->players[who];
    vec3 at; float yaw;
    if (on_piece(p)) player_rise(s, who);
    const u32 i = p->bed_piece;
    if (i < (u32)s->piece_top && s->tick >= p->seat_pause && !p->cheats.noclip && !seat_place(s, i, &at, &yaw) && bed_near(s, p->body.pos, s->pieces[i].pos, s->pieces[i].body)) take_place(s, p, DOING_LIE, 1, i, at, yaw);
    else set(s, p, DOING_LIE, 0, 0);
}

/* --- emotes --- */

void player_emote(sim *s, u32 who, u32 emote) {
    player *const p = &s->players[who];
    if (emote >= EMOTE_COUNT || p->life.dead || p->life.sleeping) return;
    if (on_piece(p)) { if (emote == EMOTE_SIT) return; player_rise(s, who); }
    if (p->in_water || !p->body.grounded) return;
    if (emote == EMOTE_SIT && player_rests(p)) return;
    set(s, p, DOING_EMOTE, emote, emote_seconds[emote]);
}

void player_deed(sim *s, u32 who, cmd_kind kind) {
    player *const p = &s->players[who];
    if (p->doing == DOING_EMOTE && !player_rests(p) && kind != CMD_EMOTE) stop(p);
}

/* --- being hit --- */

/* Only written down here: a server may have moved the body into the past for this one shot. doing_tick gets it up */
void doing_hit(sim *s, u32 who, vec3 from) {
    player *const p = &s->players[who];
    const float yaw = player_rests(p) ? p->seat_yaw : p->yaw;
    const vec3 d = v3(from.x - p->body.pos.x, 0, from.z - p->body.pos.z), ahead = look_dir(yaw, 0);
    const float front = v3_dot(d, ahead), right = d.x * cosf(yaw) - d.z * sinf(yaw);
    p->hits++;
    p->hit_from = (u8)(fabsf(front) >= fabsf(right) ? (front < -0.05f ? 2 : 0) : right > 0 ? 1 : 3);
    if (p->doing == DOING_EMOTE || p->doing == DOING_SIT) p->doing_until = s->tick ? s->tick : 1;
}

/* --- every tick, before the body moves --- */

void doing_tick(sim *s, u32 who, const sim_input *in) {
    player *const p = &s->players[who];
    if (p->life.dead) { stop(p); return; }
    if (p->life.sleeping) {
        vec3 at; float yaw;
        if (p->doing != DOING_LIE) player_lie(s, who);
        else if (p->seat && (seat_place(s, p->seat - 1, &at, &yaw) || v3_dist(at, p->body.pos) > 0.3f)) { player_rise(s, who); set(s, p, DOING_LIE, 0, 0); }   /* the bed is gone */
        return;
    }
    const int moves = in->jump || in->crouch || fabsf(in->move_x) + fabsf(in->move_z) > 0.1f, over = p->doing_until && s->tick >= p->doing_until;
    const int wet = SEA_LEVEL + s->weather.flood - p->body.pos.y > 0.7f;
    vec3 at; float yaw;
    switch (p->doing) {
    case DOING_LIE: player_rise(s, who); break;                     /* awake */
    case DOING_SIT:
        if (moves || in->attack || over || wet || (p->seat && (seat_place(s, p->seat - 1, &at, &yaw) || v3_dist(at, p->body.pos) > 0.3f))) player_rise(s, who);
        break;
    case DOING_EMOTE: if (moves || in->attack || over || wet || p->body.vel.y < -3) stop(p); break;
    case DOING_PICKUP: case DOING_EAT: case DOING_DRINK: if (in->attack || over) stop(p); break;
    case DOING_RELOAD: if (over || p->reload <= 0) stop(p); break;
    default: break;
    }
    /* At a bench or in a box, for as long as its window is open and he stands at it */
    const int box_ = p->open_container != NONE32, dev = p->open_device != NONE32;
    const int works = (box_ || dev) && !moves && v3_len(p->body.vel) < 1;
    if (p->doing == DOING_WORK && (!works || p->doing_arg != dev)) stop(p);
    if (p->doing == DOING_NONE && works) set(s, p, DOING_WORK, (u32)dev, 0);
}
