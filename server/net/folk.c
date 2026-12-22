#include "net/folk.h"
#include <stdlib.h>

enum { EVERY = 20 };                        /* ticks between two looks: rights that moved are known within a third of a second */
struct folk {
    u32 stamp_person[MAX_PEOPLE], stamp_crew[MAX_CREWS], stamp_base[MAX_BASES];     /* tick + 1 of the last change seen, 0 never */
    u32 hash_person[MAX_PEOPLE], hash_crew[MAX_CREWS], hash_base[MAX_BASES];
    u32 newest[FK_COUNT];
    int people_top, base_top;               /* as far as there ever was anything: they never come down */
};

static net_person person_view(const sim *s, u32 i) {
    const person *const q = &s->people[i];
    net_person m = { .index = i, .used = q->used, .slot = NOBODY };
    if (!q->used) return m;
    const u32 slot = person_slot(s, i);
    m.here = slot < MAX_PLAYERS; m.slot = (u16)slot; m.crew = q->crew;
    memcpy(m.name, q->name, NAME_SIZE);
    return m;
}
static net_base base_view(const sim *s, u32 i) {
    const base_state *const b = &s->bases[i];
    return (net_base){ .index = i, .used = b->used, .holder = b->used ? b->holder : 0, .pieces = !b->used ? 0 : b->pieces < 7 ? (u8)b->pieces : 7 };
}
static u32 mark(const void *p, size_t n, u64 with) { const u64 h = hash_bytes(p, n, 0x666f6c6b ^ with); return (u32)(h ^ h >> 32) | 1; }

folk *folk_create(void) {
    folk *const f = calloc(1, sizeof *f);
    if (!f) die("out of memory");
    return f;
}
void folk_destroy(folk *f) { free(f); }

void folk_tick(folk *f, const sim *s) {
    const u32 now = (u32)s->tick + 1;
    /* one kind a tick, so that no tick looks at all three tables */
    switch (s->tick % EVERY) {
    case 0: {
        f->people_top = maxi(s->people_top, f->people_top);
        for (int i = 0; i < f->people_top; i++) {
            const net_person m = person_view(s, (u32)i);
            const u32 h = m.used ? mark(m.name, NAME_SIZE, (u64)m.here | (u64)m.slot << 8 | (u64)m.crew << 32) : 0;
            if (h != f->hash_person[i]) { f->hash_person[i] = h; f->stamp_person[i] = f->newest[FK_PERSON] = now; }
        }
        break;
    }
    case 7:
        for (int i = 0; i < MAX_CREWS; i++) {
            const crew *const c = &s->crews[i];
            const u32 h = c->used ? mark(c, sizeof *c, 0) : 0;
            if (h != f->hash_crew[i]) { f->hash_crew[i] = h; f->stamp_crew[i] = f->newest[FK_CREW] = now; }
        }
        break;
    case 13: {
        f->base_top = maxi(s->base_top, f->base_top);
        for (int i = 0; i < f->base_top; i++) {
            const net_base m = base_view(s, (u32)i);
            const u32 h = m.used ? (u32)m.holder << 8 | m.pieces | 1u << 31 : 0;
            if (h != f->hash_base[i]) { f->hash_base[i] = h; f->stamp_base[i] = f->newest[FK_BASE] = now; }
        }
        break;
    }
    default: break;
    }
}

typedef struct teller { folk_send send; void *ctx; u8 buf[PROTO_FOLK * 64 + 32]; bitio b; u64 count_at; u32 count; int kind, sent, failed; } teller;
static void open_(teller *w, int kind) {
    u32 type = PM_FOLK;
    proto_folk head = { .kind = (u32)kind };
    w->b = bits_writer(w->buf, sizeof w->buf);
    bits_uint(&w->b, &type, 0, 255);
    w->count_at = w->b.at;
    proto_folk_x(&w->b, &head);
    w->count = 0; w->kind = kind;
}
static void close_(teller *w) {
    if (!w->count) return;
    w->buf[w->count_at / 8] = (u8)w->count;     /* the head's first byte */
    if (w->b.bad || w->send(w->ctx, w->buf, (u32)bits_size(&w->b))) w->failed = 1; else w->sent += (int)bits_size(&w->b);
    w->count = 0;
}
static void next(teller *w) { if (++w->count == PROTO_FOLK) { close_(w); open_(w, w->kind); } }

int folk_tell(folk *f, const sim *s, folk_seen *seen, u32 slot, const u8 *want, u8 *fresh, int *any_fresh, folk_send send, void *ctx) {
    static _Thread_local teller w;
    w.send = send; w.ctx = ctx; w.sent = 0; w.failed = 0;
    const u32 me = person_of(s, slot);
    const u16 mine = me < MAX_PEOPLE ? s->people[me].crew : 0;
    const int joined = mine != seen->crew;      /* a crew that is new to this one: its people are no strangers any more */
    if (f->newest[FK_PERSON] > seen->told[FK_PERSON] || *any_fresh || joined) {
        const u32 told = seen->told[FK_PERSON], newest = f->newest[FK_PERSON];
        static _Thread_local u8 before[MAX_PEOPLE / 8];
        memcpy(before, seen->known, sizeof before);
        open_(&w, FK_PERSON);
        for (int i = 0; i < f->people_top && !w.failed; i++) {
            const net_person m = person_view(s, (u32)i);
            const int known = seen->known[i >> 3] >> (i & 7) & 1, anew = fresh[i >> 3] >> (i & 7) & 1;
            const int wanted = m.used && (m.here || (mine && m.crew == mine) || (want[i >> 3] >> (i & 7) & 1));
            /* whoever was told of somebody hears what becomes of them, also that they left; a stranger is no news */
            if (!((known && f->stamp_person[i] > told) || (wanted && (!known || anew || (joined && m.crew == mine))))) continue;
            net_person out = m;
            proto_person_x(&w.b, &out);
            next(&w);
            seen->known[i >> 3] |= (u8)(1 << (i & 7));
        }
        close_(&w);
        if (!w.failed) { seen->told[FK_PERSON] = newest; seen->crew = mine; memset(fresh, 0, MAX_PEOPLE / 8); *any_fresh = 0; }
        else memcpy(seen->known, before, sizeof before);        /* the line is full: all of it again next time */
    }
    if (f->newest[FK_CREW] > seen->told[FK_CREW] && !w.failed) {
        const u32 told = seen->told[FK_CREW], newest = f->newest[FK_CREW];
        open_(&w, FK_CREW);
        for (int i = 0; i < MAX_CREWS && !w.failed; i++) {
            if (f->stamp_crew[i] <= told) continue;
            net_crew out = { .index = (u32)i, .c = s->crews[i] };
            proto_crew_x(&w.b, &out);
            next(&w);
        }
        close_(&w);
        if (!w.failed) seen->told[FK_CREW] = newest;
    }
    if (f->newest[FK_BASE] > seen->told[FK_BASE] && !w.failed) {
        const u32 told = seen->told[FK_BASE], newest = f->newest[FK_BASE];
        open_(&w, FK_BASE);
        for (int i = 0; i < f->base_top && !w.failed; i++) {
            if (f->stamp_base[i] <= told) continue;
            net_base out = base_view(s, (u32)i);
            proto_base_x(&w.b, &out);
            next(&w);
        }
        close_(&w);
        if (!w.failed) seen->told[FK_BASE] = newest;
    }
    return w.sent;
}
