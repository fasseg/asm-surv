#include "net/things.h"
#include <stdlib.h>

enum { NOWHERE = 0xffff, END = 0xffffffffu };
typedef struct kind_list {
    u32 limit;
    u32 *next, *prev, *seen;                /* per slot. seen: stamp of its last change, 0 = never listed */
    u16 *cell;                              /* the square it is listed in, NOWHERE for none */
    u8 *there;                              /* 0: listed as gone, for those who knew it */
    u32 head[THING_CELLS], newest[THING_CELLS], lost[THING_CELLS];
    int top;                                /* as far as slots were looked at last tick */
} kind_list;
struct things { kind_list k[TK_COUNT]; u64 tick; };

float things_reach(int kind) { return kind == TK_DROP ? 150 : 700; }

static int slots_now(const sim *s, int kind) {
    switch (kind) {
    case TK_PIECE: return s->piece_top;
    case TK_DEVICE: return s->device_top;
    case TK_LINK: return s->link_top;
    case TK_BOX: return s->container_top;
    case TK_DROP: return s->drop_top;
    default: return s->layout->node_count;
    }
}
static const u64 *stamps_of(const sim *s, int kind) {
    const sim_stamps *st = s->stamps;
    switch (kind) {
    case TK_PIECE: return st->piece;
    case TK_DEVICE: return st->device;
    case TK_LINK: return st->link;
    case TK_BOX: return st->container;
    case TK_DROP: return st->drop;
    default: return st->node;
    }
}
static int stamp_of(int kind) { static const int of[TK_COUNT] = { STAMP_PIECE, STAMP_DEVICE, STAMP_LINK, STAMP_CONTAINER, STAMP_DROP, STAMP_NODE }; return of[kind]; }

static void unlink_(kind_list *l, u32 i) {
    const u16 c = l->cell[i];
    if (c == NOWHERE) return;
    if (l->prev[i] != END) l->next[l->prev[i]] = l->next[i]; else l->head[c] = l->next[i];
    if (l->next[i] != END) l->prev[l->next[i]] = l->prev[i];
    l->cell[i] = NOWHERE;
}
static void to_front(kind_list *l, u32 i, u16 c) {
    unlink_(l, i);
    l->prev[i] = END; l->next[i] = l->head[c];
    if (l->head[c] != END) l->prev[l->head[c]] = i;
    l->head[c] = i; l->cell[i] = c;
}
/* Slot i changed, or is looked at for the first time */
static void changed(kind_list *l, const sim *s, int kind, u32 i, u32 now) {
    vec3 pos;
    const int there = proto_thing_at(s, kind, i, &pos);
    const u16 was = l->cell[i];
    if (!there) {
        /* it stays where it was, as "gone", until its slot is something else: whoever knew it is told */
        if (was == NOWHERE) return;
        to_front(l, i, was);
        l->there[i] = 0; l->seen[i] = now; l->newest[was] = now;
        return;
    }
    const u16 c = (u16)thing_cell(pos);
    if (was != NOWHERE && was != c) {
        /* Away from its old square. If it lay there as "gone", those told since then lose nothing; if it moved alive
         * (a drop rolling over the line), everybody near starts that square over. */
        const u32 since = l->there[i] ? now : l->seen[i];
        if (since > l->lost[was]) l->lost[was] = since;
        if (l->there[i]) l->newest[was] = now;
    }
    to_front(l, i, c);
    l->there[i] = 1; l->seen[i] = now; l->newest[c] = now;
}

things *things_create(sim *s) {
    things *const t = calloc(1, sizeof *t);
    if (!t) die("out of memory");
    sim_stamps_on(s);
    for (int k = 0; k < TK_COUNT; k++) {
        kind_list *const l = &t->k[k];
        l->limit = proto_thing_limit(k);
        l->next = malloc(sizeof(u32) * l->limit); l->prev = malloc(sizeof(u32) * l->limit); l->seen = calloc(l->limit, sizeof(u32));
        l->cell = malloc(sizeof(u16) * l->limit); l->there = calloc(l->limit, 1);
        if (!l->next || !l->prev || !l->seen || !l->cell || !l->there) die("out of memory");
        memset(l->cell, 0xff, sizeof(u16) * l->limit);
        for (int c = 0; c < THING_CELLS; c++) l->head[c] = END;
        l->top = slots_now(s, k);
        for (int i = 0; i < l->top; i++) changed(l, s, k, (u32)i, (u32)s->tick + 1);
    }
    t->tick = s->tick;
    return t;
}
void things_destroy(things *t) {
    if (!t) return;
    for (int k = 0; k < TK_COUNT; k++) { free(t->k[k].next); free(t->k[k].prev); free(t->k[k].seen); free(t->k[k].cell); free(t->k[k].there); }
    free(t);
}
void things_tick(things *t, const sim *s) {
    const u32 now = (u32)s->tick + 1;
    for (int k = 0; k < TK_COUNT; k++) {
        kind_list *const l = &t->k[k];
        const int top = slots_now(s, k), n = mini(maxi(top, l->top), (int)l->limit);
        l->top = top;
        /* a tick that was not looked at (never, as things are): everything again */
        if (!s->stamps->changed[stamp_of(k)] && s->tick == t->tick + 1) continue;
        const u64 *const stamp = stamps_of(s, k);
        for (int i = 0; i < n; i++) if (stamp[i] == s->tick || s->tick != t->tick + 1) changed(l, s, k, (u32)i, now);
    }
    t->tick = s->tick;
}

/* --- telling one client --- */

typedef struct teller {
    const sim *s; things_send send; void *ctx;
    u8 buf[PROTO_THINGS_BYTES + 2048];
    bitio b; u64 count_at; u32 count; int kind, cell, sent, failed;
    things_seen *seen;
} teller;
static void open_(teller *w, int kind, int cell, int reset) {
    u32 type = PM_THINGS;
    proto_things head = { .kind = (u32)kind, .cell = (u32)cell, .reset = (u32)reset };
    w->b = bits_writer(w->buf, sizeof w->buf);
    bits_uint(&w->b, &type, 0, 255);
    w->count_at = w->b.at;
    proto_things_x(&w->b, &head);
    w->count = 0; w->kind = kind; w->cell = cell;
}
static void close_(teller *w) {
    const bitio end = w->b;
    w->b.at = w->count_at; bits_uint(&w->b, &w->count, 0, 65535); w->b.at = end.at;
    if (w->b.bad || w->send(w->ctx, w->buf, (u32)bits_size(&w->b))) w->failed = 1; else w->sent += (int)bits_size(&w->b);
}
static void owner(teller *w, u32 whose) {
    things_seen *const seen = w->seen;
    if (whose >= MAX_PEOPLE || seen->owners[whose >> 3] >> (whose & 7) & 1) return;
    seen->owners[whose >> 3] |= (u8)(1 << (whose & 7)); seen->owners_fresh[whose >> 3] |= (u8)(1 << (whose & 7)); seen->owners_any = 1;
}
static void entry(teller *w, int kind, u32 i, int there) {
    net_thing m = { .index = i, .used = (u8)there };
    if (there) switch (kind) {
        case TK_PIECE: m.piece = w->s->pieces[i]; owner(w, m.piece.owner); owner(w, base_holder(w->s, m.piece.base)); break;
        case TK_DEVICE: {
            /* how long it is still its user's: the ticks that are left, the clocks of the two sides being what they are */
            const i32 left = (i32)(w->s->devices[i].held - (u32)w->s->tick);
            m.device = w->s->devices[i];
            if (m.device.kind == DEVICE_BED || !m.device.user || left <= 0) { m.device.user = m.device.kind == DEVICE_BED ? m.device.user : 0; m.device.held = 0; }
            else m.device.held = (u32)mini(left, STATION_HOLD);
            break;
        }
        case TK_LINK: m.link = w->s->links[i]; break;
        case TK_BOX: m.box = w->s->containers[i]; { vec3 pos; proto_thing_at(w->s, kind, i, &pos); m.box.pos = pos; } if (m.box.kind == 2) owner(w, m.box.player); break;
        case TK_DROP: m.drop = w->s->drops[i]; break;
        default: m.node = w->s->nodes[i]; break;
    }
    proto_thing_x(&w->b, kind, &m, 0);
    w->count++;
}

/* A whole square, in slot order, so that it can stop anywhere and go on next time whatever changes meanwhile:
 * what changes after it began has a newer stamp than `told` and follows by the ordinary way */
static void full_go(things *t, things_seen *seen, teller *w, int budget) {
    kind_list *const l = &t->k[seen->full.kind];
    const u32 top = (u32)mini(l->top, (int)l->limit);
    while (seen->full.active && !w->failed && w->sent < budget) {
        const u32 from = seen->full.next;
        u32 i = from;
        open_(w, seen->full.kind, seen->full.cell, seen->full.first);
        for (; i < top && bits_size(&w->b) < PROTO_THINGS_BYTES && w->count < 60000; i++) if (l->cell[i] == seen->full.cell && l->there[i]) entry(w, seen->full.kind, i, 1);
        close_(w);
        if (w->failed) return;                     /* the line is full: the same stretch again next time */
        seen->full.next = i; seen->full.first = 0;
        if (i >= top) { seen->told[seen->full.kind][seen->full.cell] = seen->full.told; seen->full.active = 0; }
    }
}

int things_tell(things *t, const sim *s, things_seen *seen, vec3 pos, int budget, things_send send, void *ctx, int *more) {
    static _Thread_local teller w;
    w.s = s; w.send = send; w.ctx = ctx; w.sent = 0; w.failed = 0; w.seen = seen;
    *more = 0;
    if (seen->full.active) full_go(t, seen, &w, budget);
    const float size = 2 * WORLD_HALF / THING_GRID;
    for (int k = 0; k < TK_COUNT && !seen->full.active && !w.failed; k++) {
        kind_list *const l = &t->k[k];
        const float reach = things_reach(k);
        const int x0 = clampi((int)floorf((pos.x - reach + WORLD_HALF) / size), 0, THING_GRID - 1), x1 = clampi((int)floorf((pos.x + reach + WORLD_HALF) / size), 0, THING_GRID - 1);
        const int z0 = clampi((int)floorf((pos.z - reach + WORLD_HALF) / size), 0, THING_GRID - 1), z1 = clampi((int)floorf((pos.z + reach + WORLD_HALF) / size), 0, THING_GRID - 1);
        for (int z = z0; z <= z1 && !seen->full.active && !w.failed; z++) for (int x = x0; x <= x1 && !seen->full.active && !w.failed; x++) {
            const int c = x + z * THING_GRID;
            const u32 told = seen->told[k][c], newest = l->newest[c];
            if (newest <= told) continue;
            if (w.sent >= budget) { *more = 1; continue; }
            /* the square itself, not its middle: is any of it within reach? */
            const float dx = maxf(maxf((float)x * size - WORLD_HALF - pos.x, pos.x - ((float)(x + 1) * size - WORLD_HALF)), 0);
            const float dz = maxf(maxf((float)z * size - WORLD_HALF - pos.z, pos.z - ((float)(z + 1) * size - WORLD_HALF)), 0);
            if (dx * dx + dz * dz > reach * reach) continue;
            if (!told || l->lost[c] > told) {
                seen->full = (typeof(seen->full)){ .active = 1, .kind = (u8)k, .first = 1, .cell = (u16)c, .next = 0, .told = newest };
                full_go(t, seen, &w, budget);
                continue;
            }
            /* what is newer than what it knows, newest first; a square's news goes whole or, if the line is full, again */
            open_(&w, k, c, 0);
            for (u32 i = l->head[c]; i != END && l->seen[i] > told && !w.failed; i = l->next[i]) {
                if (bits_size(&w.b) >= PROTO_THINGS_BYTES || w.count >= 60000) { close_(&w); open_(&w, k, c, 0); }
                entry(&w, k, i, l->there[i]);
            }
            if (!w.failed) close_(&w);
            if (!w.failed) seen->told[k][c] = newest;
        }
    }
    if (seen->full.active || w.failed) *more = 1;
    return w.sent;
}
