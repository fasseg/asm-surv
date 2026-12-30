#include "net/proto.h"
#include "world/caves.h"
#include <stddef.h>

/* What a doing_arg may be on the wire: every emote has to fit */
enum { DOING_ARG_MAX = 15 };
static_assert(EMOTE_COUNT - 1 <= DOING_ARG_MAX, "an emote would not cross the wire");
static_assert((int)MAX_CREATURE_DEFS <= (int)MAX_PEOPLE, "harm_what holds a creature's kind + 1 or a person + 1");

#define F(field) bits_float(b, &(field))
#define Q(field, lo, hi, n) bits_quant(b, &(field), lo, hi, n)

static void u64_x(bitio *b, u64 *v) { bits_raw(b, v, 64); }
static void double_x(bitio *b, double *v) {
    u64 raw;
    memcpy(&raw, v, 8);
    bits_raw(b, &raw, 64);
    memcpy(v, &raw, 8);
    if (!b->writing && !isfinite(*v)) { *v = 0; b->bad = 1; }
}
/* Exact, but nothing in this world is a million metres from anything */
static void vec_x(bitio *b, vec3 *v) {
    F(v->x); F(v->y); F(v->z);
    if (!b->writing && !(fabsf(v->x) <= 1e6f && fabsf(v->y) <= 1e6f && fabsf(v->z) <= 1e6f)) { b->bad = 1; *v = v3(0, 0, 0); }
}
/* An item, or none. With a content table the index is checked against it. */
static void item_x(bitio *b, u16 *item, const content *c) {
    u32 v = *item == NONE16 ? MAX_ITEMS : *item;
    bits_uint(b, &v, 0, MAX_ITEMS);
    if (!b->writing && c && v != MAX_ITEMS && v >= (u32)c->item_count) { b->bad = 1; v = MAX_ITEMS; }
    *item = v == MAX_ITEMS ? NONE16 : (u16)v;
}
/* Where things stand in the world, to 8 mm sideways and 16 mm in height */
static void place_x(bitio *b, vec3 *p) { Q(p->x, -WORLD_HALF, WORLD_HALF, 19); Q(p->y, -256, 768, 16); Q(p->z, -WORLD_HALF, WORLD_HALF, 19); }

/* Any index that may be "none": sent one higher, none as 0 */
static void opt_x(bitio *b, u32 *v, u32 limit, u32 none) {
    u32 w = *v == none || *v >= limit ? 0 : *v + 1;
    bits_uint(b, &w, 0, limit);
    *v = w ? w - 1 : none;
}
#define OPT16(field, limit) do { u32 v_ = (field) == NONE16 ? NONE32 : (field); opt_x(b, &v_, limit, NONE32); (field) = v_ == NONE32 ? NONE16 : (u16)v_; } while (0)

void proto_hello_x(bitio *b, proto_hello *m) { bits_uint(b, &m->version, 0, 65535); u64_x(b, &m->content); bits_string(b, m->name, sizeof m->name); }
void proto_welcome_x(bitio *b, proto_welcome *m) {
    u64_x(b, &m->seed); bits_uint(b, &m->version, 0, 65535);
    BITS_FLAG(b, m->rules.online); BITS_FLAG(b, m->rules.pvp); BITS_FLAG(b, m->rules.raze); BITS_UINT(b, m->rules.decay, 0, 255);
    BITS_UINT(b, m->map, 0, MAP_COUNT - 1); BITS_UINT(b, m->gen, 0, WORLD_GEN);
}
void proto_ready_x(bitio *b, proto_ready *m) { u64_x(b, &m->terrain); u64_x(b, &m->layout); }
void proto_enter_x(bitio *b, proto_enter *m) { bits_uint(b, &m->slot, 0, MAX_PLAYERS - 1); bits_varint(b, &m->tick); double_x(b, &m->time); }
static void rules_x(bitio *b, sim_rules *r) { BITS_FLAG(b, r->online); BITS_FLAG(b, r->pvp); BITS_FLAG(b, r->raze); BITS_UINT(b, r->decay, 0, 255); }
/* A name as the simulation keeps it: NAME_SIZE bytes, printable ASCII, the rest zeros. Anything else is not one */
static void name_x(bitio *b, char name[NAME_SIZE]) {
    u32 n = 0;
    while (n < NAME_SIZE - 1 && name[n]) n++;
    bits_uint(b, &n, 0, NAME_SIZE - 1);
    for (u32 i = 0; i < n && !b->bad; i++) { u32 ch = (u8)name[i]; if (b->writing && (ch < 32 || ch > 126)) ch = '?'; bits_uint(b, &ch, 32, 126); name[i] = (char)ch; }
    if (!b->writing) memset(name + n, 0, NAME_SIZE - n);
}
static void tick_x(bitio *b, u64 *v) { bits_varint(b, v); }
void proto_roster_x(bitio *b, proto_roster *m) {
    bits_uint(b, &m->slot, 0, MAX_PLAYERS - 1); BITS_FLAG(b, m->here); BITS_UINT(b, m->role, 0, 3); BITS_FLAG(b, m->away);
    BITS_UINT(b, m->crew, 0, MAX_CREWS); BITS_UINT(b, m->ping_ms, 0, 4095); OPT16(m->person, MAX_PEOPLE); u64_x(b, &m->id); bits_string(b, m->name, sizeof m->name);
}
void proto_chat_x(bitio *b, proto_chat *m) { bits_uint(b, &m->from, 0, MAX_PLAYERS); BITS_UINT(b, m->kind, 0, CHAT_KINDS - 1); bits_string(b, m->text, sizeof m->text); }
void proto_info_x(bitio *b, proto_info *m) {
    bits_string(b, m->name, sizeof m->name); bits_string(b, m->note, sizeof m->note);
    BITS_UINT(b, m->slots, 0, MAX_PLAYERS); BITS_UINT(b, m->players, 0, MAX_PLAYERS); rules_x(b, &m->rules); BITS_FLAG(b, m->locked); BITS_UINT(b, m->role, 0, 3);
    BITS_UINT(b, m->stay, 0, 65535); BITS_UINT(b, m->stay_fight, 0, 65535);
}
void proto_pings_x(bitio *b, proto_pings *m) {
    bits_uint(b, &m->count, 0, MAX_PLAYERS);
    for (u32 i = 0; i < m->count && !b->bad; i++) { BITS_UINT(b, m->slot[i], 0, MAX_PLAYERS - 1); BITS_UINT(b, m->ms[i], 0, 4095); }
}
void proto_admin_x(bitio *b, proto_admin *m) { bits_string(b, m->line, sizeof m->line); }
void proto_bans_x(bitio *b, proto_bans *m) {
    BITS_FLAG(b, m->first); bits_uint(b, &m->count, 0, PROTO_BANS);
    for (u32 i = 0; i < m->count && !b->bad; i++) { u64_x(b, &m->ban[i].id); bits_string(b, m->ban[i].name, sizeof m->ban[i].name); }
}
void proto_case_x(bitio *b, proto_case *m) { bits_string(b, m->json, sizeof m->json); }
void proto_hush_x(bitio *b, proto_hush *m) { bits_uint(b, &m->tenths, 0, 6000); }
void proto_mates_x(bitio *b, proto_mates *m) {
    bits_uint(b, &m->count, 0, CREW_SIZE);
    for (u32 i = 0; i < m->count && !b->bad; i++) { BITS_UINT(b, m->slot[i], 0, MAX_PLAYERS - 1); Q(m->pos[i].x, -WORLD_HALF, WORLD_HALF, 12); Q(m->pos[i].y, -256, 768, 10); Q(m->pos[i].z, -WORLD_HALF, WORLD_HALF, 12); }
}
/* two whole bytes: the writer fills the count in when it knows */
void proto_folk_x(bitio *b, proto_folk *m) {
    bits_uint(b, &m->count, 0, 255); bits_uint(b, &m->kind, 0, 255);
    if (m->kind >= FK_COUNT || m->count > PROTO_FOLK) b->bad = 1;
}
void proto_person_x(bitio *b, net_person *m) {
    bits_uint(b, &m->index, 0, MAX_PEOPLE - 1); BITS_FLAG(b, m->used);
    if (!m->used) { if (!b->writing) { m->here = 0; m->slot = NOBODY; m->crew = 0; memset(m->name, 0, sizeof m->name); } return; }
    BITS_FLAG(b, m->here);
    if (m->here) BITS_UINT(b, m->slot, 0, MAX_PLAYERS - 1); else if (!b->writing) m->slot = NOBODY;
    BITS_UINT(b, m->crew, 0, MAX_CREWS); name_x(b, m->name);
}
void proto_crew_x(bitio *b, net_crew *m) {
    crew *const c = &m->c;
    bits_uint(b, &m->index, 0, MAX_CREWS - 1); BITS_FLAG(b, c->used);
    if (!c->used) { if (!b->writing) *c = (crew){ 0 }; return; }
    BITS_UINT(b, c->count, 0, CREW_SIZE); BITS_UINT(b, c->founder, 0, MAX_PEOPLE - 1);
    for (int i = 0; i < CREW_SIZE; i++) { if (i < c->count) BITS_UINT(b, c->member[i], 0, MAX_PEOPLE - 1); else if (!b->writing) c->member[i] = 0; }
    name_x(b, c->name); bits_uint(b, &c->changed, 0, ~0u); tick_x(b, &c->since);
}
void proto_base_x(bitio *b, net_base *m) {
    bits_uint(b, &m->index, 0, MAX_BASES - 1); BITS_FLAG(b, m->used);
    if (!m->used) { if (!b->writing) { m->holder = 0; m->pieces = 0; } return; }
    BITS_UINT(b, m->holder, 0, MAX_PEOPLE); BITS_UINT(b, m->pieces, 0, 7);
}

/* Sideways and forward in 127 steps each way, so that "nothing" and "all the way" are exact */
static void axis_x(bitio *b, float *v) {
    i32 q = (i32)lroundf(clampf(isfinite(*v) ? *v : 0, -1, 1) * 127);
    bits_int(b, &q, -127, 127);
    *v = (float)q / 127;
}
static void held_x(bitio *b, sim_input *in) {
    axis_x(b, &in->move_x); axis_x(b, &in->move_z);
    bits_angle(b, &in->yaw, 16); Q(in->pitch, -1.5708f, 1.5708f, 15);       /* the range sim_input_clean lets through */
    BITS_FLAG(b, in->jump); BITS_FLAG(b, in->sprint); BITS_FLAG(b, in->crouch); BITS_FLAG(b, in->attack); BITS_FLAG(b, in->aim);
}
void proto_input_snap(sim_input *in) {
    u8 buf[16];
    bitio w = bits_writer(buf, sizeof buf);
    if (!isfinite(in->yaw)) in->yaw = 0;
    if (!isfinite(in->pitch)) in->pitch = 0;
    held_x(&w, in);
    bitio r = bits_reader(buf, sizeof buf);
    held_x(&r, in);
}
static int same_input(const sim_input *a, const sim_input *b) {
    return a->move_x == b->move_x && a->move_z == b->move_z && a->yaw == b->yaw && a->pitch == b->pitch &&
           a->jump == b->jump && a->sprint == b->sprint && a->crouch == b->crouch && a->attack == b->attack && a->aim == b->aim;
}
void proto_input_x(bitio *b, proto_input *m) {
    bits_uint(b, &m->seq, 0, ~0u); bits_uint(b, &m->view, 0, ~0u); bits_uint(b, &m->count, 1, PROTO_REPEAT);
    sim_input before = { 0 };
    for (u32 i = 0; i < m->count && i < PROTO_REPEAT && !b->bad; i++) {
        /* Somebody who stands or walks straight on sends one bit for each repeat */
        sim_input now = m->in[i];
        if (b->writing) proto_input_snap(&now);
        u32 same = i && same_input(&now, &before);
        if (i) bits_flag(b, &same);
        if (same) now = before; else held_x(b, &now);
        if (!b->writing) m->in[i] = now;
        before = now;
    }
}

void proto_self_x(bitio *b, proto_self *m) {
    vec_x(b, &m->pos); vec_x(b, &m->vel); vec_x(b, &m->ground_normal);
    F(m->stamina); F(m->fall_speed); F(m->swing); F(m->reload); F(m->draw);
    BITS_FLAG(b, m->grounded); BITS_FLAG(b, m->crouching); BITS_FLAG(b, m->sprinting); BITS_FLAG(b, m->in_water);
    BITS_FLAG(b, m->dead); BITS_FLAG(b, m->sleeping); BITS_FLAG(b, m->rests); BITS_UINT(b, m->hotbar, 0, HOTBAR - 1);
}
void proto_body_x(bitio *b, proto_body *m, const content *c) {
    survival *const l = &m->life;
    Q(l->health, 0, 100, 10); Q(l->food, 0, 100, 10); Q(l->water, 0, 100, 10); Q(l->body_temp, 20, 45, 10);
    Q(l->wetness, 0, 100, 8); Q(l->toxicity, 0, 100, 10); Q(l->radiation, 0, 100, 10); Q(l->bleeding, 0, 100, 10); Q(l->infection, 0, 100, 10);
    BITS_FLAG(b, l->fracture); BITS_FLAG(b, l->sheltered);
    Q(l->air_temp, -100, 100, 9); F(l->armor); F(l->insulation_cold); F(l->insulation_heat);
    F(m->carry_weight); F(m->carry_max);
    for (int i = 0; i < WEAR_COUNT; i++) item_x(b, &m->worn[i], c);
    item_x(b, &m->held, c);
    vec_x(b, &m->spawn);
}
void proto_world_x(bitio *b, proto_world *m) {
    weather *const w = &m->weather;
    double_x(b, &m->time);
    BITS_UINT(b, w->kind, 0, WEATHER_KIND_COUNT - 1); BITS_UINT(b, w->season, 0, SEASON_COUNT - 1);
    Q(w->intensity, 0, 1, 8); Q(w->wind, 0, 64, 8); bits_angle(b, &w->wind_yaw, 8);
    Q(w->cloud, 0, 1, 7); Q(w->rain, 0, 1, 7); Q(w->snow, 0, 1, 7); Q(w->dust, 0, 1, 7); Q(w->acid, 0, 1, 7);
    F(w->flood);
    BITS_UINT(b, m->climate_stage, 0, 5);
}

void proto_actor_x(bitio *b, net_actor *a, int kind, u32 groups, const content *c) {
    if (groups & AG_MOVE) { place_x(b, &a->pos); Q(a->vel.x, -40, 40, 9); Q(a->vel.y, -40, 40, 9); Q(a->vel.z, -40, 40, 9); }
    if (groups & AG_LOOK) { bits_angle(b, &a->yaw, 11); if (kind == NK_PLAYER) Q(a->pitch, -1.6f, 1.6f, 9); }
    if (groups & AG_GEAR) {
        if (kind == NK_PLAYER) { bits_uint(b, &a->look, 0, LOOK_MAX); item_x(b, &a->def, c); for (int i = 0; i < WEAR_COUNT; i++) item_x(b, &a->worn[i], c); }
        else { BITS_UINT(b, a->def, 0, MAX_CREATURE_DEFS - 1); if (!b->writing && c && a->def >= c->creature_count) { b->bad = 1; a->def = 0; } }
    }
    if (groups & AG_ACT) {
        if (kind == NK_PLAYER) {
            BITS_UINT(b, a->flags, 0, 511); BITS_UINT(b, a->draw, 0, 15); BITS_FLAG(b, a->empty);
            BITS_UINT(b, a->hits, 0, 255); BITS_UINT(b, a->hit_from, 0, 3);
            u32 busy = a->doing != DOING_NONE;
            bits_flag(b, &busy);
            if (busy) { BITS_UINT(b, a->doing, 1, DOING_COUNT - 1); BITS_UINT(b, a->doing_arg, 0, DOING_ARG_MAX); BITS_UINT(b, a->doing_since, 0, 0xffff); }
            else if (!b->writing) a->doing = a->doing_arg = 0, a->doing_since = 0;
        } else {
            BITS_UINT(b, a->flags, 0, 255); BITS_UINT(b, a->anim, 0, 15);
            /* its health comes along when it is news to this receiver */
            u32 vital = (groups & AG_VITAL) != 0;
            bits_flag(b, &vital);
            if (vital) BITS_UINT(b, a->vital, 0, VITAL_FULL);
            if (!b->writing) a->told = (u8)vital;
        }
    }
}


void proto_stack_x(bitio *b, item_stack *s, const content *c) {
    u32 there = !stack_empty(s), parts = 0;
    bits_flag(b, &there);
    if (!there) { if (!b->writing) *s = EMPTY_STACK; return; }
    if (!b->writing) *s = EMPTY_STACK;
    item_x(b, &s->item, c);
    BITS_VARINT(b, s->count); BITS_VARINT(b, s->durability); BITS_VARINT(b, s->charge);
    BITS_UINT(b, s->quality, 0, 255); BITS_UINT(b, s->material, 0, 255); BITS_UINT(b, s->flags, 0, 255);
    for (int i = 0; i < STACK_PARTS; i++) parts |= (u32)(s->parts[i].item != NONE16) << i;
    bits_uint(b, &parts, 0, (1u << STACK_PARTS) - 1);
    for (int i = 0; i < STACK_PARTS; i++) {
        if (!(parts >> i & 1)) continue;
        item_x(b, &s->parts[i].item, c); BITS_UINT(b, s->parts[i].material, 0, 255); BITS_UINT(b, s->parts[i].quality, 0, 255);
        if (!b->writing && (s->parts[i].item == NONE16 || (c && s->parts[i].material != 0xff && s->parts[i].material >= c->material_count))) b->bad = 1;
    }
    if (!b->writing && (s->item == NONE16 || !s->count || (c && s->material != 0xff && s->material >= c->material_count))) { b->bad = 1; *s = EMPTY_STACK; }
}

void proto_shots_x(bitio *b, proto_shots *m, const content *c) {
    bits_uint(b, &m->tick, 0, ~0u); bits_flag(b, &m->all); bits_uint(b, &m->count, 0, PROTO_SHOTS);
    for (u32 i = 0; i < m->count && !b->bad; i++) {
        net_shot *const p = &m->shot[i];
        bits_uint(b, &p->index, 0, MAX_PROJECTILES - 1);
        BITS_UINT(b, p->kind, 0, PROJ_FIRE); BITS_UINT(b, p->from_player, 0, 2); OPT16(p->owner, MAX_PEOPLE); item_x(b, &p->item, c);
        Q(p->pos.x, -WORLD_HALF, WORLD_HALF, 19); Q(p->pos.y, -200, 1848, 17); Q(p->pos.z, -WORLD_HALF, WORLD_HALF, 19);
        Q(p->vel.x, -1024, 1024, 14); Q(p->vel.y, -1024, 1024, 14); Q(p->vel.z, -1024, 1024, 14); Q(p->gravity, 0, 32, 6);
        if (!b->writing && p->owner == NONE16) p->owner = NOBODY;
    }
}

u32 proto_thing_limit(int kind) {
    static const u32 limits[TK_COUNT] = { MAX_PIECES, MAX_DEVICES, MAX_LINKS, MAX_CONTAINERS, MAX_DROPS, MAX_NODES };
    return kind >= 0 && kind < TK_COUNT ? limits[kind] : 0;
}
static vec3 piece_pos(const sim *s, u32 i) { return i < MAX_PIECES ? s->pieces[i].pos : v3(0, 0, 0); }
static vec3 device_pos(const sim *s, u32 i) { return i < MAX_DEVICES ? piece_pos(s, s->devices[i].piece) : v3(0, 0, 0); }
int proto_thing_at(const sim *s, int kind, u32 i, vec3 *pos) {
    switch (kind) {
    case TK_PIECE: *pos = s->pieces[i].pos; return s->pieces[i].used;
    case TK_DEVICE: *pos = device_pos(s, i); return s->devices[i].used;
    case TK_LINK: *pos = device_pos(s, s->links[i].a); return s->links[i].used;
    case TK_BOX: {
        const container *c = &s->containers[i];
        *pos = c->kind == 0 ? piece_pos(s, c->owner) : c->kind == 1 && i < (u32)s->layout->loot_count ? s->layout->loot[i].pos : c->pos;
        return c->used && !(c->kind == 1 && !c->looted);
    }
    case TK_DROP: *pos = s->drops[i].pos; return s->drops[i].used && !stack_empty(&s->drops[i].stack);
    default: {
        const node_spawn *at = &s->layout->nodes[i];
        *pos = at->pos;
        return s->nodes[i].gone || s->nodes[i].hp < maxf(s->c->nodes[at->type].hp * at->scale, 0.1f) - 1e-3f;
    }
    }
}
void proto_things_x(bitio *b, proto_things *m) {
    /* the count first and in two whole bytes: the writer fills it in when it knows */
    bits_uint(b, &m->count, 0, 65535); bits_uint(b, &m->kind, 0, TK_COUNT - 1); bits_uint(b, &m->cell, 0, THING_CELLS - 1); bits_flag(b, &m->reset);
}
/* An angle in 256 steps: what the stamps tell apart */
static void turn_x(bitio *b, float *a) { bits_angle(b, a, 8); }
void proto_thing_x(bitio *b, int kind, net_thing *t, const content *c) {
    bits_uint(b, &t->index, 0, proto_thing_limit(kind) - 1);
    BITS_FLAG(b, t->used);
    if (!t->used) return;
    switch (kind) {
    case TK_PIECE: {
        piece *const p = &t->piece;
        p->used = 1;
        BITS_UINT(b, p->def, 0, MAX_PIECES_DEF - 1);
        if (!b->writing && c && p->def >= c->piece_count) { b->bad = 1; p->def = 0; }
        vec_x(b, &p->pos); F(p->yaw); F(p->hp); Q(p->stability, 0, 1, 8);
        BITS_UINT(b, p->open, 0, 3); BITS_FLAG(b, p->on); BITS_UINT(b, p->room_sides, 0, 255);
        /* whose it is, how it is locked and which base it belongs to: what sim_may and claim_problem ask */
        OPT16(p->device, MAX_DEVICES); OPT16(p->owner, MAX_PEOPLE); BITS_UINT(b, p->lock, 0, LOCK_KINDS - 1); OPT16(p->base, MAX_BASES);
        if (!b->writing) p->body = PHYS_NONE;
        break;
    }
    case TK_DEVICE: {
        device *const d = &t->device;
        u32 lit = (u32)(clampf(d->satisfied, 0, 1) * 8), burns = d->fuel > 0, works = d->queue[0].count != 0;
        d->used = 1;
        BITS_UINT(b, d->kind, 0, DEVICE_COUNT - 1); BITS_FLAG(b, d->active); BITS_FLAG(b, d->starved);
        bits_uint(b, &d->piece, 0, MAX_PIECES - 1); OPT16(d->container, MAX_CONTAINERS); item_x(b, &d->filter, c);
        bits_uint(b, &lit, 0, 8); bits_flag(b, &burns); bits_flag(b, &works);
        /* a turret's target: a creature, or with fights allowed a player */
        u32 at = d->target < MAX_CREATURES ? d->target + 1 : (d->target & ~0xffffu) == TURRET_AT_PLAYER && (d->target & 0xffffu) < MAX_PLAYERS ? MAX_CREATURES + 1 + (d->target & 0xffffu) : 0;
        turn_x(b, &d->aim_yaw); turn_x(b, &d->aim_pitch); bits_uint(b, &at, 0, MAX_CREATURES + MAX_PLAYERS);
        /* whose work is in it, or whose it still is for a while (station_user): `held` travels as the ticks that are left */
        if (works) OPT16(d->queue[0].who, MAX_PEOPLE);
        BITS_UINT(b, d->user, 0, MAX_PEOPLE);
        if (d->user) bits_uint(b, &d->held, 0, STATION_HOLD); else if (!b->writing) d->held = 0;
        if (!b->writing) {
            d->target = !at ? NONE32 : at <= MAX_CREATURES ? at - 1 : TURRET_AT_PLAYER + (at - MAX_CREATURES - 1);
            if (!works || d->queue[0].who == NONE16) d->queue[0].who = NOBODY;
            /* enough for how it looks from outside; who opens it is told the numbers (own_panel) */
            d->satisfied = (float)lit / 8;
            d->fuel = burns ? maxf(d->fuel, 1) : 0;
            d->queue[0].count = works ? (u16)maxi(d->queue[0].count, 1) : 0;
        }
        break;
    }
    case TK_LINK: t->link.used = 1; BITS_UINT(b, t->link.kind, 0, 2); BITS_UINT(b, t->link.a, 0, MAX_DEVICES - 1); BITS_UINT(b, t->link.b, 0, MAX_DEVICES - 1); break;
    case TK_BOX: {
        container *const k = &t->box;
        k->used = 1;
        BITS_UINT(b, k->slots, 0, CONTAINER_SLOTS); BITS_FLAG(b, k->looted); BITS_UINT(b, k->kind, 0, 2);
        opt_x(b, &k->owner, MAX_PIECES, NONE32); OPT16(k->player, MAX_PEOPLE); vec_x(b, &k->pos);
        if (!b->writing && k->player == NONE16) k->player = NOBODY;
        break;
    }
    case TK_DROP: t->drop.used = 1; proto_stack_x(b, &t->drop.stack, c); vec_x(b, &t->drop.pos); if (!b->writing && stack_empty(&t->drop.stack)) b->bad = 1; break;
    default: F(t->node.hp); BITS_UINT(b, t->node.gone, 0, NODE_CLEARED); break;
    }
}

void proto_own_bag_x(bitio *b, own_bag *m, const content *c) {
    bits_raw(b, &m->mask, OWN_SLOTS);
    for (int i = 0; i < OWN_SLOTS && !b->bad; i++) if (m->mask >> i & 1) proto_stack_x(b, &m->slot[i], c);
}
void proto_own_craft_x(bitio *b, own_craft *m, const content *c) {
    for (int i = 0; i < QUEUE_LEN && !b->bad; i++) {
        u32 there = m->q[i].count != 0;
        bits_flag(b, &there);
        if (!there) { if (!b->writing) { memset(&m->q[i], 0, sizeof m->q[i]); for (int k = 0; k < 6; k++) m->q[i].inputs[k] = EMPTY_STACK; } continue; }
        BITS_UINT(b, m->q[i].recipe, 0, MAX_RECIPES - 1); BITS_VARINT(b, m->q[i].count); F(m->q[i].progress);
        if (!b->writing && ((c && m->q[i].recipe >= c->recipe_count) || !m->q[i].count)) b->bad = 1;
        for (int k = 0; k < 6; k++) proto_stack_x(b, &m->q[i].inputs[k], c);
    }
}
void proto_own_know_x(bitio *b, own_know *m, const content *c) {
    (void)c;
    for (int i = 0; i < MAX_RESEARCH; i++) BITS_UINT(b, m->known[i], 0, 2);
    for (int i = 0; i < MAX_ITEMS; i++) BITS_FLAG(b, m->studied[i]);
    BITS_VARINT(b, m->insight);
}
void proto_own_skill_x(bitio *b, float skill[SKILL_COUNT]) { for (int i = 0; i < SKILL_COUNT; i++) Q(skill[i], 0, 100, 14); }
void proto_own_misc_x(bitio *b, own_misc *m) {
    opt_x(b, &m->bed_piece, MAX_PIECES, NONE32); opt_x(b, &m->open_container, MAX_CONTAINERS, NONE32); opt_x(b, &m->open_device, MAX_DEVICES, NONE32);
    BITS_FLAG(b, m->cheats.god); BITS_FLAG(b, m->cheats.noclip); BITS_FLAG(b, m->cheats.build_free); BITS_FLAG(b, m->cheats.craft_free);
    BITS_VARINT(b, m->stats.kills); BITS_VARINT(b, m->stats.crafted); BITS_VARINT(b, m->stats.built); BITS_VARINT(b, m->stats.harvested);
    BITS_VARINT(b, m->stats.deaths); BITS_VARINT(b, m->stats.raids_survived); F(m->stats.distance);
    BITS_VARINT(b, m->caves_seen);
}
void proto_own_person_x(bitio *b, own_person *m) {
    OPT16(m->person, MAX_PEOPLE); BITS_UINT(b, m->crew, 0, MAX_CREWS); BITS_UINT(b, m->invite, 0, MAX_CREWS); BITS_UINT(b, m->grace_crew, 0, MAX_CREWS); BITS_UINT(b, m->grace_person, 0, MAX_PEOPLE);
    bits_uint(b, &m->rights, 0, ~0u); BITS_VARINT(b, m->pieces); BITS_VARINT(b, m->devices);
    tick_x(b, &m->joined); tick_x(b, &m->invited); tick_x(b, &m->grace_until); tick_x(b, &m->unstuck); tick_x(b, &m->founder_seen); tick_x(b, &m->unstuck_at); tick_x(b, &m->fight_until);
}
void proto_own_show_x(bitio *b, own_show *m) {
    bits_uint(b, &m->look, 0, LOOK_MAX); BITS_UINT(b, m->hits, 0, 255); BITS_UINT(b, m->hit_from, 0, 3);
    BITS_UINT(b, m->harm, 0, HARM_COUNT - 1);
    if (m->harm) BITS_UINT(b, m->harm_what, 0, MAX_PEOPLE); else if (!b->writing) m->harm_what = 0;
    BITS_UINT(b, m->doing, 0, DOING_COUNT - 1);
    if (!m->doing) return;
    BITS_UINT(b, m->doing_arg, 0, DOING_ARG_MAX); tick_x(b, &m->since); tick_x(b, &m->until);
    F(m->yaw); vec_x(b, &m->stood);
}
void proto_own_left_x(bitio *b, own_left *m) {
    bits_uint(b, &m->count, 0, OWN_PLACES);
    for (u32 i = 0; i < m->count && !b->bad; i++) { Q(m->pos[i].x, -WORLD_HALF, WORLD_HALF, 12); Q(m->pos[i].y, -256, 768, 10); Q(m->pos[i].z, -WORLD_HALF, WORLD_HALF, 12); }
}
void proto_own_raid_x(bitio *b, own_raid *m) {
    bits_uint(b, &m->count, 0, OWN_RAIDS);
    for (u32 i = 0; i < m->count && !b->bad; i++) {
        bits_uint(b, &m->at[i].base, 0, MAX_BASES - 1); BITS_UINT(b, m->at[i].raid, 1, OWN_RAID_MAX); tick_x(b, &m->at[i].until);
        Q(m->at[i].pos.x, -WORLD_HALF, WORLD_HALF, 12); Q(m->at[i].pos.y, -256, 768, 10); Q(m->at[i].pos.z, -WORLD_HALF, WORLD_HALF, 12);
    }
}
void proto_own_pipes_x(bitio *b, own_pipes *m) {
    u32 has = m->dev != NONE32;
    bits_flag(b, &has);
    if (!has) { if (!b->writing) *m = (own_pipes){ .dev = NONE32 }; return; }
    bits_uint(b, &m->dev, 0, MAX_DEVICES - 1); BITS_FLAG(b, m->dirty);
    BITS_VARINT(b, m->made); BITS_VARINT(b, m->used); BITS_VARINT(b, m->stored); BITS_VARINT(b, m->capacity);
}
void proto_own_box_x(bitio *b, own_box *m, const content *c) {
    bits_uint(b, &m->index, 0, MAX_CONTAINERS - 1); bits_uint(b, &m->slots, 0, CONTAINER_SLOTS); bits_uint(b, &m->mask, 0, ~0u);
    for (u32 i = 0; i < CONTAINER_SLOTS && !b->bad; i++) if (m->mask >> i & 1) { if (i >= m->slots) b->bad = 1; else proto_stack_x(b, &m->slot[i], c); }
}
void proto_own_stock_x(bitio *b, own_stock *m, const content *c) {
    bits_uint(b, &m->count, 0, STOCK_CHESTS);
    for (u32 i = 0; i < m->count && !b->bad; i++) {
        BITS_UINT(b, m->at[i].box, 0, MAX_CONTAINERS - 1); BITS_UINT(b, m->at[i].slots, 0, CONTAINER_SLOTS);
        if (!b->writing) for (u32 k = 0; k < i; k++) if (m->at[k].box == m->at[i].box) b->bad = 1;
        u32 news = m->at[i].mask != 0;
        bits_flag(b, &news);
        if (news) bits_uint(b, &m->at[i].mask, 1, ~0u); else m->at[i].mask = 0;
        for (u32 q = 0; q < CONTAINER_SLOTS && news && !b->bad; q++) if (m->at[i].mask >> q & 1) { if (q >= m->at[i].slots) b->bad = 1; else proto_stack_x(b, &m->slot[i][q], c); }
    }
}
void proto_stock_apply(stock_told *t, const own_stock *m) {
    const stock_told old = *t;
    t->count = (int)m->count;
    for (u32 i = 0; i < m->count; i++) {
        int was = 0;
        while (was < old.count && old.box[was] != m->at[i].box) was++;
        t->box[i] = m->at[i].box; t->slots[i] = m->at[i].slots;
        for (u32 q = 0; q < CONTAINER_SLOTS; q++) t->slot[i][q] = q >= m->at[i].slots ? EMPTY_STACK : m->at[i].mask >> q & 1 ? m->slot[i][q] : was < old.count ? old.slot[was][q] : EMPTY_STACK;
    }
}
void proto_own_panel_x(bitio *b, own_panel *m, const content *c) {
    bits_uint(b, &m->index, 0, MAX_DEVICES - 1);
    F(m->stored); F(m->water_stored); F(m->temperature); F(m->fuel); F(m->satisfied); F(m->progress); F(m->timer);
    for (int i = 0; i < QUEUE_LEN && !b->bad; i++) {
        u32 there = m->q[i].count != 0;
        bits_flag(b, &there);
        if (!there) { if (!b->writing) { memset(&m->q[i], 0, sizeof m->q[i]); m->q[i].who = NOBODY; for (int k = 0; k < 6; k++) m->q[i].inputs[k] = EMPTY_STACK; } continue; }
        BITS_UINT(b, m->q[i].recipe, 0, MAX_RECIPES - 1); BITS_VARINT(b, m->q[i].count); OPT16(m->q[i].who, MAX_PEOPLE);
        if (!b->writing && m->q[i].who == NONE16) m->q[i].who = NOBODY;
        if (!b->writing && ((c && m->q[i].recipe >= c->recipe_count) || !m->q[i].count)) b->bad = 1;
        for (int k = 0; k < 6; k++) proto_stack_x(b, &m->q[i].inputs[k], c);
    }
}

void proto_cmd_x(bitio *b, sim_cmd *m) {
    u32 has_pos = m->pos.x != 0 || m->pos.y != 0 || m->pos.z != 0 || m->yaw != 0, has_slots = 0;
    for (int i = 0; i < 6; i++) has_slots |= m->slots[i] != 0;
    u32 letters = 0;
    while (letters < NAME_SIZE && m->text[letters]) letters++;           /* a crew's name: it need not end with 0, and the simulation cleans it */
    BITS_UINT(b, m->kind, 0, CMD_COUNT - 1);
    BITS_VARINT(b, m->a); BITS_VARINT(b, m->b); BITS_VARINT(b, m->n);
    bits_flag(b, &has_pos); bits_flag(b, &has_slots); bits_uint(b, &letters, 0, NAME_SIZE);
    for (u32 i = 0; i < NAME_SIZE; i++) { if (i < letters) { u32 ch = (u8)m->text[i]; bits_uint(b, &ch, 1, 255); m->text[i] = (char)ch; } else if (!b->writing) m->text[i] = 0; }
    if (has_pos) { vec_x(b, &m->pos); F(m->yaw); } else if (!b->writing) { m->pos = v3(0, 0, 0); m->yaw = 0; }
    for (int i = 0; i < 6; i++) { if (has_slots) BITS_UINT(b, m->slots[i], 0, 65535); else if (!b->writing) m->slots[i] = 0; }
}

void proto_event_x(bitio *b, sim_event *e) {
    u32 has_pos2 = e->pos2.x != 0 || e->pos2.y != 0 || e->pos2.z != 0, has_text = e->text[0] != 0;
    /* Most events are steps and blows: small numbers, no index, a place. Those take 11 to 15 bytes. */
    u32 has_value = e->value != 0, who = e->who < MAX_PLAYERS ? e->who : MAX_PLAYERS;
    u64 id = e->id, index = (u32)(e->index + 1);                       /* "none" is all ones: sent as 0 */
    BITS_UINT(b, e->kind, 0, EV_COUNT - 1); bits_varint(b, &id); bits_varint(b, &index);
    if (id > 65535 || index > 0xffffffffull) b->bad = 1;
    place_x(b, &e->pos); bits_uint(b, &who, 0, MAX_PLAYERS);
    bits_flag(b, &has_value); bits_flag(b, &has_pos2); bits_flag(b, &has_text);
    if (has_value) F(e->value);
    if (!b->writing) { e->id = (u16)id; e->index = (u32)index - 1; e->who = who == MAX_PLAYERS ? NOBODY : (u16)who; if (!has_value) e->value = 0; }
    if (has_pos2) place_x(b, &e->pos2); else if (!b->writing) e->pos2 = v3(0, 0, 0);
    if (has_text) bits_string(b, e->text, sizeof e->text); else if (!b->writing) e->text[0] = 0;
}

/* --- is it the same game on both sides? --- */

u64 proto_content_hash(const content *c) { return hash_bytes(c, offsetof(content, error), 0x61736d2d73757276ull + PROTO_VERSION); }
u64 proto_terrain_hash(const terrain *t) {
    u64 h = hash_bytes(t->height, sizeof t->height, t->seed);
    /* Caves are holes in that ground: where they lie and what air they have. None: the hash every older world had */
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i]; const cave_shape *sh = cave_shape_of(c);
        h = hash_bytes(&c->shape, 1, h); h = hash_bytes(&c->lair, 1, h); h = hash_bytes(&c->pos, sizeof c->pos, h); h = hash_bytes(&c->yaw, sizeof c->yaw, h);
        h = hash_bytes(sh->volumes, sizeof *sh->volumes * (size_t)sh->volume_count, h);
    }
    return h;
}
u64 proto_layout_hash(const world_layout *w) {
    u64 h = (u64)w->node_count << 32 | (u32)w->loot_count;
    /* field by field: the padding between them is nobody's */
    for (int i = 0; i < w->node_count; i++) { h = hash_bytes(&w->nodes[i].type, sizeof w->nodes[i].type, h); h = hash_bytes(&w->nodes[i].pos, sizeof(vec3), h); }
    for (int i = 0; i < w->loot_count; i++) { h = hash_bytes(&w->loot[i].table, sizeof w->loot[i].table, h); h = hash_bytes(&w->loot[i].pos, sizeof(vec3), h); }
    return h;
}
void proto_app_hash(const content *c, u8 out[32]) {
    for (u64 i = 0; i < 4; i++) { const u64 h = hash_bytes(c, offsetof(content, error), 0x70726f746f000000ull + PROTO_VERSION * 16 + i); memcpy(out + 8 * i, &h, 8); }
}
