#include "net/snapshot.h"
#include <stdlib.h>

enum { VITAL_AT = 4 };              /* where AG_VITAL sits in a replica and in the wire form */
static_assert(1 << VITAL_AT == AG_VITAL && VITAL_AT == AG_COUNT - 1);
#define VITAL_MARK(v) (2u * (u32)(v) + 1)

void snap_actor_of_player(const sim *s, u32 who, net_actor *a) {
    const player *p = &s->players[who];
    const item_stack *h = &p->bag[p->hotbar % HOTBAR];
    *a = (net_actor){ .pos = p->body.pos, .vel = p->body.vel, .yaw = player_rests(p) ? p->seat_yaw : p->yaw, .pitch = p->pitch, .def = stack_empty(h) ? NONE16 : h->item,
                      .look = p->look, .doing = p->doing, .doing_arg = p->doing_arg, .hits = p->hits, .hit_from = p->hit_from };
    if (p->doing) a->doing_since = (u16)p->doing_since;
    for (int i = 0; i < WEAR_COUNT; i++) a->worn[i] = stack_empty(&p->worn[i]) ? NONE16 : p->worn[i].item;
    a->flags = (u16)((p->body.grounded ? ACT_GROUNDED : 0) | (p->crouching ? ACT_CROUCH : 0) | (p->life.dead ? ACT_DEAD : 0) | (p->draw > 0 ? ACT_AIM : 0) |
                    (p->swing > 0 ? ACT_SWING : 0) | (p->sprinting ? ACT_SPRINT : 0) | (p->in_water ? ACT_WATER : 0) | (p->life.sleeping ? ACT_ASLEEP : 0));
    /* any pull shows as one, and a full one as full */
    a->draw = (u8)ceilf(clampf(p->draw, 0, 1) * 15);
    a->empty = !stack_empty(h) && !h->charge;
}
void snap_actor_of_creature(const sim *s, u32 index, net_actor *a) {
    const creature *c = &s->creatures[index];
    const float full = maxf(s->c->creatures[c->def].hp, 1);
    /* rounded up: only what is dead shows an empty bar */
    *a = (net_actor){ .pos = c->body.pos, .vel = c->body.vel, .yaw = c->yaw, .def = c->def, .anim = c->anim & 15,
                      .vital = c->mode == CM_DEAD || c->hp <= 0 ? 0 : (u8)clampi((int)ceilf(c->hp / full * VITAL_FULL), 1, VITAL_FULL),
                      .flags = (u8)((c->body.grounded ? ACT_GROUNDED : 0) | (c->mode == CM_DEAD ? ACT_DEAD : 0)) };
    for (int i = 0; i < WEAR_COUNT; i++) a->worn[i] = NONE16;
}

void snap_wire_make(snap_wire *w, const net_actor *a, int kind) {
    net_actor copy = *a;
    memset(w->bytes, 0, sizeof w->bytes);
    for (int g = 0; g < AG_COUNT; g++) {
        bitio b = bits_writer(w->bytes[g], SNAP_GROUP_BYTES);
        /* a creature's health: what it does once more, with the health behind it. Its mark is of the health alone */
        if (1 << g != AG_VITAL) proto_actor_x(&b, &copy, kind, 1u << g, 0); else if (kind == NK_CREATURE) proto_actor_x(&b, &copy, kind, AG_ACT | AG_VITAL, 0);
        w->bits[g] = (u8)b.at;
        w->hash[g] = 1 << g == AG_VITAL ? VITAL_MARK(kind == NK_CREATURE ? copy.vital : VITAL_FULL) : (u32)hash_bytes(w->bytes[g], SNAP_GROUP_BYTES, 77 + (u64)g) | 1;      /* never 0: that is "nothing sent yet" */
    }
    w->pos = a->pos;
    w->used = 1;
}

static void put_bits(bitio *b, const u8 *bytes, int bits) {
    for (int at = 0; at < bits; at += 8) { u64 v = bytes[at / 8]; bits_raw(b, &v, mini(8, bits - at)); }
}

typedef struct want { u16 id; u8 groups; u16 prio; u16 bits; const snap_wire *w; replica *r; } want;
static int by_prio(const void *a, const void *b) { return (int)((const want *)b)->prio - (int)((const want *)a)->prio; }

static replica *replica_of(snap_client *sc, u32 id) {
    const u32 kind = id >> NK_SHIFT, index = id & NK_INDEX;
    if (kind == NK_PLAYER && index < MAX_PLAYERS) return &sc->players[index];
    if (kind == NK_CREATURE && index < MAX_CREATURES) return &sc->creatures[index];
    if (kind == NK_META && index < 2) return &sc->meta[index];
    return 0;
}

static void lost(snap_client *sc, snap_packet *p) {
    for (int i = 0; i < p->count; i++) {
        replica *const r = replica_of(sc, p->e[i].id);
        if (!r) continue;
        if (p->e[i].groups == SNAP_GONE) { if (!r->known && r->seq[0] == p->seq) r->again |= SNAP_GONE; continue; }
        for (int g = 0; g < AG_COUNT; g++) if ((p->e[i].groups >> g & 1) && r->seq[g] == p->seq) r->again |= (u8)(1 << g);
    }
    p->used = 0;
}
void snap_verdict(snap_client *sc, u32 tag, int delivered) {
    snap_packet *const p = &sc->ring[tag % SNAP_RING];
    if (!p->used || p->seq != (u16)tag) return;
    if (delivered) p->used = 0; else lost(sc, p);
}

/* One candidate: what of this entity has the client not got? */
static void consider(want *list, int *n, replica *r, const snap_wire *w, u32 id, int wanted, int vital, vec3 eye) {
    if (!wanted || !w || !w->used) {
        if (r->known || (r->again & SNAP_GONE)) list[(*n)++] = (want){ .id = (u16)id, .groups = SNAP_GONE, .prio = 60000, .bits = 0, .r = r };
        return;
    }
    u8 groups = r->known ? r->again & (AG_ALL | (vital ? AG_VITAL : 0)) : AG_ALL;
    u16 bits = 0;
    for (int g = 0; g < AG_COUNT; g++) if (1 << g != AG_VITAL && r->hash[g] != w->hash[g]) groups |= (u8)(1 << g);
    /* a client takes whoever it meets for whole: health is news only once it is not, and only to whom it concerns */
    if (!r->known) r->hash[VITAL_AT] = VITAL_MARK(VITAL_FULL);
    if (vital && r->hash[VITAL_AT] != w->hash[VITAL_AT]) groups |= AG_VITAL;
    if (!groups) { r->prio = 0; return; }
    if (groups & AG_VITAL) groups |= AG_ACT;            /* it rides on that group */
    for (int g = 0; g < AG_COUNT; g++) if ((groups >> g & 1) && !(1 << g == AG_ACT && (groups & AG_VITAL))) bits += w->bits[g];
    /* Waiting makes it more urgent, the faster the nearer it is; what the client has never seen, and what it wears, at once */
    const float d = v3_dist(eye, w->pos);
    r->prio = (u16)mini(r->prio + 2 + (int)(600 / (d + 10)) + (r->known ? 0 : 200) + (groups & AG_GEAR ? 100 : 0), 50000);
    list[(*n)++] = (want){ .id = (u16)id, .groups = groups, .prio = r->prio, .bits = bits, .w = w, .r = r };
}

int snap_build(snap_client *sc, const snap_job *j, u8 *out, int cap, u32 *tag) {
    static _Thread_local want list[MAX_PLAYERS + MAX_CREATURES + 4];
    const sim *const s = j->s;
    const player *const me = &s->players[j->who];
    const u16 seq = ++sc->seq ? sc->seq : ++sc->seq;                          /* 0 would mean "no verdict wanted" */
    snap_packet *const rec = &sc->ring[seq % SNAP_RING];
    if (rec->used) lost(sc, rec);                                             /* no verdict in three seconds: as good as lost */
    *rec = (snap_packet){ .seq = seq, .used = 1 };
    bitio b = bits_writer(out, (size_t)mini(cap, maxi(j->budget, 96)));
    u32 type = PM_SNAPSHOT, tick = j->tick, ack = j->ack, flag;
    bits_uint(&b, &type, 0, 255); bits_uint(&b, &tick, 0, ~0u); bits_uint(&b, &ack, 0, ~0u);

    proto_self self = { .pos = me->body.pos, .vel = me->body.vel, .ground_normal = me->body.ground_normal, .stamina = me->life.stamina, .fall_speed = me->fall_speed,
        .swing = me->swing, .reload = me->reload, .draw = me->draw, .grounded = me->body.grounded, .crouching = me->crouching, .sprinting = me->sprinting,
        .in_water = me->in_water, .dead = me->life.dead, .sleeping = me->life.sleeping, .rests = (u8)player_rests(me), .hotbar = me->hotbar % HOTBAR };
    proto_self_x(&b, &self);

    /* The owner's own numbers and the sky: only when they changed, or got lost */
    u8 scratch[128];
    for (u32 m = 0; m < 2; m++) {
        bitio sb = bits_writer(scratch, sizeof scratch);
        memset(scratch, 0, sizeof scratch);
        if (m == META_BODY) {
            const item_stack *h = &me->bag[me->hotbar % HOTBAR];
            proto_body body = { .life = me->life, .carry_weight = me->carry_weight, .carry_max = me->carry_max, .held = stack_empty(h) ? NONE16 : h->item, .spawn = me->spawn };
            for (int i = 0; i < WEAR_COUNT; i++) body.worn[i] = stack_empty(&me->worn[i]) ? NONE16 : me->worn[i].item;
            proto_body_x(&sb, &body, 0);
        } else {
            proto_world world = { .time = 0, .weather = s->weather, .climate_stage = s->climate_stage };
            proto_world_x(&sb, &world);                                       /* the hash leaves the clock out: it always runs */
        }
        replica *const r = &sc->meta[m];
        const u32 h = (u32)hash_bytes(scratch, sizeof scratch, m) | 1;
        flag = h != r->hash[0] || (r->again & 1) || (m == META_WORLD && j->tick - sc->world_tick >= SIM_HZ);
        if (flag && bits_left(&b) < bits_size(&sb) + 16) flag = 0;
        bits_flag(&b, &flag);
        if (!flag) continue;
        if (m == META_WORLD) { proto_world world = { .time = s->time, .weather = s->weather, .climate_stage = s->climate_stage }; proto_world_x(&b, &world); sc->world_tick = j->tick; }
        else put_bits(&b, scratch, (int)sb.at);
        r->hash[0] = h; r->seq[0] = seq; r->again = 0; r->known = 1;
        rec->e[rec->count++] = (snap_entry){ (u16)(NK_META << NK_SHIFT | m), 1 };
    }

    /* Everybody else, most urgent first, while there is room */
    int n = 0;
    const vec3 eye = me->body.pos;
    for (u32 i = 0; i < MAX_PLAYERS; i++) if (i != j->who) consider(list, &n, &sc->players[i], &j->cache->players[i], NK_PLAYER << NK_SHIFT | i, j->see->see_player[i], 0, eye);
    for (u32 i = 0; i < j->creatures && i < MAX_CREATURES; i++) {
        const int fake = j->decoy && i == j->decoy_index;
        consider(list, &n, &sc->creatures[i], fake ? j->decoy : &j->cache->creatures[i], NK_CREATURE << NK_SHIFT | i, fake || j->see->see_creature[i], j->vital && (j->vital[i >> 3] >> (i & 7) & 1), eye);
    }
    qsort(list, (size_t)n, sizeof *list, by_prio);
    for (int i = 0; i < n && rec->count < SNAP_ENTRIES; i++) {
        const want *const w = &list[i];
        if (b.end - b.at < (u64)w->bits + 24) continue;                       /* this one waits; a smaller one may still fit */
        u32 kind = w->id >> NK_SHIFT, index = w->id & NK_INDEX, groups = w->groups == SNAP_GONE ? 16 : w->groups & AG_ALL;
        flag = 1;
        bits_flag(&b, &flag); bits_uint(&b, &kind, 0, 1); bits_uint(&b, &index, 0, kind == NK_PLAYER ? MAX_PLAYERS - 1 : MAX_CREATURES - 1); bits_uint(&b, &groups, 1, 16);
        replica *const r = w->r;
        if (w->groups == SNAP_GONE) { *r = (replica){ .seq = { seq } }; }
        else {
            for (int g = 0; g < AG_COUNT; g++) if (w->groups >> g & 1) {
                if (!(1 << g == AG_ACT && (w->groups & AG_VITAL))) put_bits(&b, w->w->bytes[g], w->w->bits[g]);      /* VITAL_AT comes after and holds both */
                r->hash[g] = w->w->hash[g]; r->seq[g] = seq;
            }
            r->again &= (u8)~w->groups; r->known = 1; r->prio = 0;
        }
        rec->e[rec->count++] = (snap_entry){ w->id, w->groups };
        sc->sent_entries++;
    }
    flag = 0;
    bits_flag(&b, &flag);
    if (b.bad) { lost(sc, rec); return 0; }                                   /* cannot happen: room was checked. Then everything in it counts as not sent */
    sc->sent_bytes += bits_size(&b); sc->packets++;
    *tag = seq;
    return (int)bits_size(&b);
}
