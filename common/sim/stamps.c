/* When each thing last changed in a way that others can see. The one place that knows: once a tick, after everything
 * else, a mark is taken of what shows of every thing and compared with the mark of the tick before. Nobody who changes
 * a thing has to say so, and nothing that changes a thing can forget to. What "shows" means is written down here, in the
 * functions named after the things. Nothing of this is saved, and it costs nothing until somebody asks for it. */
#include "sim/sim.h"
#include <stdlib.h>
#include <stddef.h>

typedef struct stamps_work {
    sim_stamps out;                              /* first: s->stamps points here */
    u64 piece[MAX_PIECES], device[MAX_DEVICES], container[MAX_CONTAINERS], drop[MAX_DROPS], node[MAX_NODES], creature[MAX_CREATURES], link[MAX_LINKS];
    u64 inside[MAX_CONTAINERS];                  /* what a container held when somebody last had it open */
    int top[STAMP_KINDS];                        /* as far as there was anything the tick before */
} stamps_work;

#define K1 0x9e3779b97f4a7c15ull
#define K2 0xc2b2ae3d27d4eb4full
#define K3 0x165667b19e3779f9ull
#define K4 0xd6e8feb86659fd93ull
#define K5 0xff51afd7ed558ccdull
/* A change of one of the words always changes the mark; 0 is kept for "nothing there" */
static u64 mark(u64 a, u64 b, u64 c, u64 d, u64 e) {
    u64 h = (a + 1) * K1 ^ b * K2 ^ c * K3 ^ d * K4 ^ e * K5;
    h ^= h >> 32;
    return h ? h : 1;
}
static u64 two(float a, float b) { u32 x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4); return (u64)x | (u64)y << 32; }
static u64 turn(float a) { return (u8)(i32)floorf(a * (128 / PI_F)); }           /* an angle in 256 steps */

/* Everything of a piece but its physics body and when it was built */
static_assert(offsetof(piece, lock) == 36 && offsetof(piece, body) == 40 && sizeof(piece) == 48, "of_piece reads the piece as words up to its lock");
static u64 of_piece(const piece *p) {
    if (!p->used) return 0;
    u64 w[4]; u32 last;
    memcpy(w, p, 32); memcpy(&last, (const char *)p + 32, 4);
    return mark(w[0], w[1], w[2], w[3], (u64)last | (u64)p->lock << 32);
}
/* What a device looks like from outside: whether it runs, how brightly, whether it burns or works, where a turret points.
 * What its panel shows (stores, queue, progress) is for whoever has it open: that is compared by who sends it. */
static u64 of_device(const device *d) {
    if (!d->used) return 0;
    const u64 lit = (u64)(clampf(d->satisfied, 0, 1) * 8), burns = d->fuel > 0, works = d->queue[0].count != 0;
    return mark((u64)d->kind | (u64)d->active << 8 | (u64)d->starved << 16 | (u64)d->piece << 24,
                (u64)d->container | (u64)d->filter << 16 | lit << 32 | burns << 40 | works << 41 | turn(d->aim_yaw) << 48 | turn(d->aim_pitch) << 56,
                d->target, (u64)d->user | (u64)d->queue[0].who << 16, 0);     /* whose work is in it: sim_may_open asks */
}
/* A container from outside; what is in it only while somebody has it open (`inside`) */
static u64 of_container(const container *c, u64 inside) {
    if (!c->used) return 0;
    return mark((u64)c->slots | (u64)c->looted << 8 | (u64)c->kind << 16 | (u64)c->owner << 32, (u64)c->player, two(c->pos.x, c->pos.y), two(c->pos.z, 0), inside);
}
static u64 of_drop(const drop *d) { return d->used ? mark(hash_bytes(&d->stack, sizeof d->stack, 0), two(d->pos.x, d->pos.y), two(d->pos.z, 0), 0, 0) : 0; }
/* Not the time until it grows again: that runs on every tick. Small enough to be its own mark */
static u64 of_node(const node_state *n) { return two(n->hp, 0) | (u64)n->gone << 32 | 1ull << 40; }
/* Where it is, where it looks, what it does and how it is; not its timers, its plans or how it moves on */
static u64 of_creature(const creature *c) {
    if (!c->used) return 0;
    return mark((u64)c->mode | (u64)c->raid << 8 | (u64)c->anim << 16 | (u64)c->def << 24 | (u64)c->target << 40,
                two(c->body.pos.x, c->body.pos.y), two(c->body.pos.z, c->yaw), two(c->hp, 0), 0);
}
static u64 of_link(const link *l) { return l->used ? (u64)l->kind | (u64)l->a << 8 | (u64)l->b << 24 | 1ull << 40 : 0; }

static int there(const sim *s, int kind) {
    switch (kind) {
    case STAMP_PIECE: return s->piece_top;
    case STAMP_DEVICE: return s->device_top;
    case STAMP_CONTAINER: return s->container_top;
    case STAMP_DROP: return s->drop_top;
    case STAMP_NODE: return s->layout->node_count;
    case STAMP_CREATURE: return s->creature_top;
    default: return s->link_top;
    }
}

/* What somebody looks into: the containers that are open, and those of the devices that are */
static void look_inside(const sim *s, stamps_work *w) {
    for (int i = 0; i < s->player_top; i++) {
        if (!player_active(s, (u32)i)) continue;
        const player *p = &s->players[i];
        u32 c = p->open_container;
        if (c >= MAX_CONTAINERS && p->open_device < MAX_DEVICES && s->devices[p->open_device].used) c = s->devices[p->open_device].container;
        if (c < MAX_CONTAINERS && s->containers[c].used) w->inside[c] = hash_bytes(s->containers[c].slot, sizeof(item_stack) * s->containers[c].slots, 1);
    }
}

/* all: every slot gets the stamp, changed or not, used or not */
static void take(sim *s, stamps_work *w, int all) {
    const u64 now = s->tick;
    look_inside(s, w);
    #define KIND(K, name, expr) do { \
        const int top = there(s, K), n = all ? (int)COUNT(w->name) : maxi(top, w->top[K]); \
        int changed = 0; \
        for (int i = 0; i < n; i++) { \
            const u64 m = i < top ? (expr) : 0; \
            if (m == w->name[i] && !all) continue; \
            w->name[i] = m; w->out.name[i] = now; changed++; \
        } \
        w->top[K] = top; w->out.changed[K] = changed; \
        if (changed) w->out.newest[K] = now; \
    } while (0)
    KIND(STAMP_PIECE, piece, of_piece(&s->pieces[i]));
    KIND(STAMP_DEVICE, device, of_device(&s->devices[i]));
    KIND(STAMP_CONTAINER, container, of_container(&s->containers[i], w->inside[i]));
    KIND(STAMP_DROP, drop, of_drop(&s->drops[i]));
    KIND(STAMP_NODE, node, of_node(&s->nodes[i]));
    KIND(STAMP_CREATURE, creature, of_creature(&s->creatures[i]));
    KIND(STAMP_LINK, link, of_link(&s->links[i]));
    #undef KIND
}

const sim_stamps *sim_stamps_on(sim *s) {
    if (s->stamps) return s->stamps;
    stamps_work *w = calloc(1, sizeof *w);
    if (!w) die("stamps: out of memory");
    s->stamps = &w->out;
    take(s, w, 1);
    return s->stamps;
}
void stamps_tick(sim *s) { if (s->stamps) take(s, (stamps_work *)s->stamps, 0); }
void stamps_all(sim *s) { if (s->stamps) take(s, (stamps_work *)s->stamps, 1); }
void stamps_forget(sim *s) { free(s->stamps); s->stamps = 0; }
