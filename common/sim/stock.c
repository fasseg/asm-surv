/* What the chests of the base hold, for whoever makes, builds or mends something near them: which chests count, how much
 * of each kind lies in them, and taking it out. The simulation, the server that tells a client of them and the screens
 * all ask here, so that they mean the same chests. */
#include "sim/sim.h"
#include <stdlib.h>
#include <stdio.h>

/* Where the chests stand: a list for each square of the ground plan, made when first asked for and kept up by build.c.
 * Nothing of it is saved, and what it names is looked at again before it counts. */
enum { BUCKETS = 1024 };
#define SQUARE STOCK_RANGE                       /* so that whatever is in range stands in one of nine squares */
typedef struct stock_work { int top; i16 head[BUCKETS], next[MAX_DEVICES]; } stock_work;
static_assert(MAX_DEVICES <= 32767, "the lists hold devices as i16");

static int square(float v) { return (int)floorf(v / SQUARE); }
static u32 bucket(int x, int z) { return hash_u32((u32)x * 73856093u ^ (u32)z * 19349663u) % BUCKETS; }
static const piece *chest_piece(const sim *s, u32 dev) {
    const device *const d = &s->devices[dev];
    return d->used && d->kind == DEVICE_CONTAINER && d->container < MAX_CONTAINERS && s->containers[d->container].used && d->piece < MAX_PIECES && s->pieces[d->piece].used ? &s->pieces[d->piece] : 0;
}
static void add(stock_work *w, u32 dev, vec3 p) {
    i16 *const head = &w->head[bucket(square(p.x), square(p.z))];
    w->next[dev] = *head; *head = (i16)dev;
}
/* Devices that a test sets down by hand are above the top: then it is made anew */
static const stock_work *work(sim *s) {
    stock_work *w = s->stock_work;
    if (w && w->top >= s->device_top) return w;
    if (!w && !(w = s->stock_work = malloc(sizeof *w))) die("stock: out of memory");
    memset(w->head, 0xff, sizeof w->head);
    for (int i = s->device_top - 1; i >= 0; i--) { const piece *const p = chest_piece(s, (u32)i); if (p) add(w, (u32)i, p->pos); }
    w->top = s->device_top;
    return w;
}
void stock_forget(sim *s) { free(s->stock_work); s->stock_work = 0; }
void stock_built(sim *s, u32 dev) {
    if (!s->stock_work) return;
    const piece *const p = chest_piece(s, dev);
    if (p) add(s->stock_work, dev, p->pos);
    s->stock_work->top = maxi(s->stock_work->top, (int)dev + 1);
}
void stock_gone(sim *s, u32 dev, vec3 pos) {
    if (!s->stock_work || s->devices[dev].kind != DEVICE_CONTAINER) return;
    for (i16 *at = &s->stock_work->head[bucket(square(pos.x), square(pos.z))]; *at >= 0; at = &s->stock_work->next[*at])
        if (*at == (i16)dev) { *at = s->stock_work->next[dev]; return; }
}

/* May that player draw on it from anywhere in range? Alone everything is theirs. Online it stands in a base of theirs and
 * they have the right to use it: that leaves out what is private to somebody else, also for the holder of the base, who
 * may open it but has to go there. */
static int counts(const sim *s, u32 who, u32 at) {
    return !s->rules.online || (s->pieces[at].base < MAX_BASES && base_member(s, s->pieces[at].base, who) && sim_may(s, who, at, RIGHT_USE));
}

typedef struct chests { int count; float far[STOCK_CHESTS]; u16 *box; } chests;
/* Nearest first, and of two equally far the one with the lower number: the same on every machine */
static void consider(const sim *s, u32 who, vec3 from, u32 at, u16 k, chests *c) {
    const float far = v3_dist(s->pieces[at].pos, from);
    if (!(far <= STOCK_RANGE)) return;
    int i = c->count;
    while (i > 0 && (far < c->far[i - 1] || (far == c->far[i - 1] && k < c->box[i - 1]))) i--;
    if (i == STOCK_CHESTS || !counts(s, who, at)) return;
    if (c->count < STOCK_CHESTS) c->count++;
    for (int j = c->count - 1; j > i; j--) { c->far[j] = c->far[j - 1]; c->box[j] = c->box[j - 1]; }
    c->far[i] = far; c->box[i] = k;
}

int stock_chests(const sim *s, u32 who, vec3 from, u16 out[STOCK_CHESTS]) {
    chests c = { .box = out };
    if (who >= MAX_PLAYERS || !s->players[who].used || !isfinite(from.x) || !isfinite(from.z)) return 0;
    if (s->stock_told) {                         /* a client: of the others it doesn't know what is in them */
        for (int i = 0; i < s->stock_told->count; i++) {
            const container *const k = &s->containers[s->stock_told->box[i]];
            if (k->used && k->kind == 0 && k->owner < MAX_PIECES && s->pieces[k->owner].used) consider(s, who, from, k->owner, s->stock_told->box[i], &c);
        }
        return c.count;
    }
    const stock_work *const w = work((sim *)s);  /* nothing of the state changes */
    u32 done[9];
    int n = 0;
    for (int k = 0; k < 9; k++) {
        const u32 b = bucket(square(from.x) + k % 3 - 1, square(from.z) + k / 3 - 1);
        int again = 0;                           /* two squares may share a list */
        for (int j = 0; j < n; j++) again |= done[j] == b;
        if (again) continue;
        done[n++] = b;
        for (int i = w->head[b]; i >= 0; i = w->next[i]) if (chest_piece(s, (u32)i)) consider(s, who, from, s->devices[i].piece, s->devices[i].container, &c);
    }
    return c.count;
}

/* One ingredient is one kind of thing: only quality and wear may differ. They average out in the queue. */
int stock_alike(const item_stack *a, const item_stack *b) {
    if (a->item != b->item || a->material != b->material || a->flags != b->flags || a->charge != b->charge) return 0;
    for (int i = 0; i < STACK_PARTS; i++)
        if (a->parts[i].item != NONE16 || b->parts[i].item != NONE16) return stack_same(a, b);
    return 1;
}
/* The same for all that are alike */
static u32 kind_hash(const item_stack *a) {
    u32 h = hash_u32((u32)a->item | (u32)a->material << 16 | (u32)a->flags << 24) ^ a->charge * 0x9e3779b1u, parts = 0;
    for (int i = 0; i < STACK_PARTS; i++) if (a->parts[i].item != NONE16) parts = hash_u32(parts ^ ((u32)a->parts[i].item | (u32)a->parts[i].material << 16 | (u32)a->parts[i].quality << 24)) + (u32)i + 1;
    if (parts) h ^= hash_u32(parts ^ (u32)a->quality ^ (u32)a->durability << 8);
    return hash_u32(h);
}

void stock_open(const sim *s, u32 who, stock_list *k) {
    k->chests = k->kinds = 0;
    if (who >= MAX_PLAYERS) return;
    k->chests = stock_chests(s, who, s->players[who].body.pos, k->box);
    if (!k->chests) return;
    u16 seen[2 * STOCK_KINDS];                   /* kinds by their hash, + 1. Never more than half full */
    memset(seen, 0, sizeof seen);
    for (int i = 0; i < k->chests; i++) {
        const container *const c = &s->containers[k->box[i]];
        k->in[i] = c->slot; k->slots[i] = (u8)mini(c->slots, CONTAINER_SLOTS);
        for (int t = 0; s->stock_told && t < s->stock_told->count; t++) if (s->stock_told->box[t] == k->box[i]) { k->in[i] = s->stock_told->slot[t]; k->slots[i] = s->stock_told->slots[t]; }
        for (int q = 0; q < k->slots[i]; q++) {
            const item_stack *const st = &k->in[i][q];
            if (stack_empty(st) || st->item >= s->c->item_count) continue;
            u32 at = kind_hash(st) % COUNT(seen);
            while (seen[at] && !stock_alike(&k->kind[seen[at] - 1].like, st)) at = (at + 1) % COUNT(seen);
            if (!seen[at]) {
                if (k->kinds == STOCK_KINDS) continue;       /* what lies farthest away is left out, everywhere alike */
                k->kind[k->kinds++] = (stock_kind){ .like = *st };
                seen[at] = (u16)k->kinds;
            }
            k->kind[seen[at] - 1].count += st->count;
        }
    }
}

int stock_count(const stock_list *k, int item) {
    u32 n = 0;
    for (int i = 0; i < k->kinds; i++) if (k->kind[i].like.item == item) n += k->kind[i].count;
    return (int)n;
}

int stock_take(sim *s, const stock_list *k, const item_stack *like, int count) {
    int taken = 0;
    for (int i = 0; i < k->chests && taken < count; i++)
        for (int q = 0; q < k->slots[i] && taken < count; q++) {
            item_stack *const st = &s->containers[k->box[i]].slot[q];
            if (stack_empty(st) || !stock_alike(like, st)) continue;
            const int n = mini(st->count, count - taken);
            st->count = (u16)(st->count - n);
            if (!st->count) *st = EMPTY_STACK;
            taken += n;
        }
    return taken;
}

/* --- paying for what is built or mended --- */

static int need_of(const amount *a, float share) { return (int)ceilf((float)a->count * share - 1e-4f); }

int stock_lacks(const sim *s, u32 who, const stock_list *k, const amount *cost, int count, float share, char *out, size_t size) {
    for (int i = 0; i < count; i++) {
        const int need = need_of(&cost[i], share), have = slots_count(s->players[who].bag, BAG_SLOTS, cost[i].item) + stock_count(k, cost[i].item);
        if (have >= need) continue;
        if (have) snprintf(out, size, "Needs %d %s, %d missing", need, s->c->items[cost[i].item].name, need - have);
        else snprintf(out, size, "Needs %d %s", need, s->c->items[cost[i].item].name);
        return 1;
    }
    return 0;
}

void stock_pay(sim *s, u32 who, const stock_list *k, const amount *cost, int count, float share) {
    for (int i = 0; i < count; i++) {
        int left = need_of(&cost[i], share);
        left -= slots_take(s->players[who].bag, BAG_SLOTS, cost[i].item, left);
        for (int j = 0; j < k->kinds && left > 0; j++) if (k->kind[j].like.item == cost[i].item) left -= stock_take(s, k, &k->kind[j].like, left);
    }
}
