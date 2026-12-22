/* Creatures and drops by where they are, for whoever asks what is around a spot: a list per 16 m square, made when
 * first asked for in a tick and kept up as drops appear. Nothing of it is saved; each game has its own. */
#include "sim/sim.h"
#include <stdlib.h>

enum { BUCKETS = 4096, THINGS = MAX_CREATURES + MAX_DROPS };
#define SQUARE 16.0f
typedef struct near_work { u64 tick; u32 serial; int made; i16 head[BUCKETS], next[THINGS]; u8 in[THINGS]; } near_work;
static_assert(THINGS < 32768, "the lists hold slots as i16");

static u32 bucket(int x, int z) { return hash_u32((u32)x * 73856093u ^ (u32)z * 19349663u) % BUCKETS; }
static int square(float v) { return (int)floorf(v / SQUARE); }
static void add(near_work *g, int id, vec3 p) {
    const u32 b = bucket(square(p.x), square(p.z));
    g->next[id] = g->head[b]; g->head[b] = (i16)id; g->in[id] = 1;
}
static int current(const sim *s) { const near_work *g = s->near_work; return g && g->made && g->tick == s->tick && g->serial == s->near_serial; }

static near_work *fresh(sim *s) {
    if (current(s)) return s->near_work;
    near_work *g = s->near_work;
    if (!g && !(g = s->near_work = malloc(sizeof *g))) die("near: out of memory");
    memset(g->head, 0xff, sizeof g->head);
    memset(g->in, 0, sizeof g->in);
    for (int i = s->drop_top - 1; i >= 0; i--) if (s->drops[i].used) add(g, MAX_CREATURES + i, s->drops[i].pos);
    for (int i = s->creature_top - 1; i >= 0; i--) if (s->creatures[i].used) add(g, i, s->creatures[i].body.pos);
    g->made = 1; g->tick = s->tick; g->serial = s->near_serial;
    return g;
}

void near_forget(sim *s) { free(s->near_work); s->near_work = 0; }
void near_changed(sim *s) { s->near_serial++; }

void near_drop(sim *s, u32 slot) {
    const int id = MAX_CREATURES + (int)slot, was = current(s);
    s->near_serial++;
    if (!was || s->near_work->in[id]) return;    /* a slot used twice in a tick: made again when next asked */
    add(s->near_work, id, s->drops[slot].pos);
    s->near_work->serial = s->near_serial;
}

/* Slots of what may be within `radius` of pos on the ground plan, rising, each once. More than there are: the caller
 * looks at each. Whoever moves creatures or drops and asks again in the same tick says near_changed first. */
static int around(sim *s, vec3 pos, float radius, int first, int last, u16 *out, int max) {
    const near_work *const g = fresh(s);
    int n = 0;
    const int x0 = square(pos.x - radius), x1 = square(pos.x + radius), z0 = square(pos.z - radius), z1 = square(pos.z + radius);
    u32 looked[9]; int looked_n = 0;             /* two squares may share a list */
    for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
        const u32 b = bucket(x, z);
        int again = 0;
        for (int k = 0; k < looked_n; k++) again |= looked[k] == b;
        if (again) continue;
        looked[looked_n++] = b;
        for (int id = g->head[b]; id >= 0; id = g->next[id]) {
            if (id < first || id >= last) continue;
            if (n >= max) return -1;
            int k = n++;                         /* a few each time: sorted as they come */
            for (; k && out[k - 1] > (u16)(id - first); k--) out[k] = out[k - 1];
            out[k] = (u16)(id - first);
        }
    }
    return n;
}
int near_creatures(sim *s, vec3 pos, float radius, u16 *out, int max) { return radius > SQUARE ? -1 : around(s, pos, radius, 0, MAX_CREATURES, out, max); }
int near_drops(sim *s, vec3 pos, float radius, u16 *out, int max) { return radius > SQUARE ? -1 : around(s, pos, radius, MAX_CREATURES, THINGS, out, max); }
