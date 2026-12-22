#include "net/proto.h"
#include <stddef.h>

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

void proto_hello_x(bitio *b, proto_hello *m) { bits_uint(b, &m->version, 0, 65535); u64_x(b, &m->content); bits_string(b, m->name, sizeof m->name); }
void proto_welcome_x(bitio *b, proto_welcome *m) {
    u64_x(b, &m->seed); bits_uint(b, &m->version, 0, 65535);
    BITS_FLAG(b, m->rules.online); BITS_FLAG(b, m->rules.pvp); BITS_FLAG(b, m->rules.raze);
}
void proto_ready_x(bitio *b, proto_ready *m) { u64_x(b, &m->terrain); u64_x(b, &m->layout); }
void proto_enter_x(bitio *b, proto_enter *m) { bits_uint(b, &m->slot, 0, MAX_PLAYERS - 1); bits_uint(b, &m->tick, 0, ~0u); double_x(b, &m->time); }
static void rules_x(bitio *b, sim_rules *r) { BITS_FLAG(b, r->online); BITS_FLAG(b, r->pvp); BITS_FLAG(b, r->raze); }
void proto_roster_x(bitio *b, proto_roster *m) {
    bits_uint(b, &m->slot, 0, MAX_PLAYERS - 1); BITS_FLAG(b, m->here); BITS_UINT(b, m->role, 0, 3);
    BITS_UINT(b, m->crew, 0, 65535); BITS_UINT(b, m->ping_ms, 0, 4095); bits_string(b, m->name, sizeof m->name);
}
void proto_chat_x(bitio *b, proto_chat *m) { bits_uint(b, &m->from, 0, MAX_PLAYERS); BITS_UINT(b, m->kind, 0, CHAT_KINDS - 1); bits_string(b, m->text, sizeof m->text); }
void proto_info_x(bitio *b, proto_info *m) {
    bits_string(b, m->name, sizeof m->name); bits_string(b, m->note, sizeof m->note);
    BITS_UINT(b, m->slots, 0, MAX_PLAYERS); BITS_UINT(b, m->players, 0, MAX_PLAYERS); rules_x(b, &m->rules); BITS_FLAG(b, m->locked); BITS_UINT(b, m->role, 0, 3);
}
void proto_pings_x(bitio *b, proto_pings *m) {
    bits_uint(b, &m->count, 0, MAX_PLAYERS);
    for (u32 i = 0; i < m->count && !b->bad; i++) { BITS_UINT(b, m->slot[i], 0, MAX_PLAYERS - 1); BITS_UINT(b, m->ms[i], 0, 4095); }
}
void proto_admin_x(bitio *b, proto_admin *m) { bits_string(b, m->line, sizeof m->line); }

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
    BITS_FLAG(b, m->dead); BITS_FLAG(b, m->sleeping); BITS_UINT(b, m->hotbar, 0, HOTBAR - 1);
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
        if (kind == NK_PLAYER) { item_x(b, &a->def, c); for (int i = 0; i < WEAR_COUNT; i++) item_x(b, &a->worn[i], c); }
        else { BITS_UINT(b, a->def, 0, MAX_CREATURE_DEFS - 1); if (!b->writing && c && a->def >= c->creature_count) { b->bad = 1; a->def = 0; } }
    }
    if (groups & AG_ACT) {
        BITS_UINT(b, a->flags, 0, 255); BITS_UINT(b, a->anim, 0, 15);
        if (kind == NK_PLAYER) { BITS_UINT(b, a->draw, 0, 15); BITS_FLAG(b, a->empty); } else if (!b->writing) a->draw = a->empty = 0;
    }
}

void proto_piece_x(bitio *b, net_piece *p, const content *c) {
    bits_uint(b, &p->index, 0, MAX_PIECES - 1);
    BITS_FLAG(b, p->used);
    if (!p->used) return;
    BITS_UINT(b, p->def, 0, MAX_PIECES_DEF - 1);
    if (!b->writing && c && p->def >= c->piece_count) { b->bad = 1; p->def = 0; }
    vec_x(b, &p->pos); F(p->yaw); F(p->hp); Q(p->stability, 0, 1, 8);
    BITS_UINT(b, p->open, 0, 2); BITS_FLAG(b, p->on); BITS_UINT(b, p->owner, 0, 255);
}

void proto_cmd_x(bitio *b, sim_cmd *m) {
    u32 has_pos = m->pos.x != 0 || m->pos.y != 0 || m->pos.z != 0 || m->yaw != 0, has_slots = 0;
    for (int i = 0; i < 6; i++) has_slots |= m->slots[i] != 0;
    BITS_UINT(b, m->kind, 0, CMD_SLEEP);
    BITS_VARINT(b, m->a); BITS_VARINT(b, m->b); BITS_VARINT(b, m->n);
    bits_flag(b, &has_pos); bits_flag(b, &has_slots);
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
u64 proto_terrain_hash(const terrain *t) { return hash_bytes(t->height, sizeof t->height, t->seed); }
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
