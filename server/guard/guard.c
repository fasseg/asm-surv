#include "guard/guard.h"
#include <stdlib.h>
#include <unistd.h>

/* Weight per event, half-life in hours of play, and the most one kind can add. A case needs CASE_AT, so a single
 * statistical kind can never open one alone. */
static const struct { const char *name; float weight, half_life, cap; u8 hard; } kinds[EVI_COUNT] = {
    [EVI_IMPOSSIBLE] = { "impossible_command", 20, 200, 100, 1 }, [EVI_MALFORMED]  = { "malformed_message", 20, 200, 100, 1 },
    [EVI_CLOCK]      = { "fast_clock", 8, 4, 40, 0 },              [EVI_FLOOD]      = { "command_flood", 4, 1, 25, 0 },
    [EVI_LAG_SWITCH] = { "lag_switch", 10, 6, 35, 0 },             [EVI_SNAP]       = { "aim_snap", 12, 10, 45, 0 },
    [EVI_REACTION]   = { "reaction", 12, 10, 45, 0 },              [EVI_WALL_TRACK] = { "tracks_hidden", 8, 10, 45, 0 },
    [EVI_DECOY]      = { "tracks_decoy", 15, 20, 55, 0 },
};
#define SUSPECT_AT 20.0f
#define CASE_AT 60.0f
#define PROVEN_AT 95.0f         /* hard evidence only: five events, one bug in our client must not convict */

static const struct { float per_second, burst; } rates[RATE_COUNT] = {
    [RATE_ACT] = { 15, 30 }, [RATE_BAG] = { 30, 80 }, [RATE_BUILD] = { 12, 30 }, [RATE_CHAT] = { 0.7f, 5 }, [RATE_SHOW] = { 1, 5 } };

#define INPUT_BURST 15.0f       /* a quarter of a second may arrive late */
#define CLOCK_WINDOW (10 * GUARD_HZ)
#define DEG_F (PI_F / 180)
#define HISTORY 8
#define SHOTS_JUDGED 24
#define EXPOSURES_JUDGED 16
#define CHANCES_JUDGED 12

typedef struct chase { vec3 from; float turn; int ticks, on; } chase;
typedef struct watch {
    int used; guard_role role; u32 record;
    float inputs, rate[RATE_COUNT];
    float ahead; int window, flood;             /* ahead: input ticks asked for beyond the time that passed */
    struct { float yaw, pitch, error; u32 id; } past[HISTORY]; u32 at;
    /* snaps */
    u32 shot_id; int landed, hit_ago, shots, snaps, counted;          /* landed: ticks since the view jumped onto a target */
    /* reactions */
    u32 seen_id; int hidden, exposed, counting, exposures, quick;
    /* following the unseen */
    u32 follow_id; chase follow, bait; int chances, followed;
    guard_decoy decoy; vec3 decoy_step; int decoy_left, decoy_wait;
    int gaps;
} watch;

struct guard {
    guard_rules rules; rng rng; double now; u32 next_id;
    watch slot[GUARD_SLOTS];
    guard_record record[GUARD_RECORDS];
    guard_notice notice[GUARD_NOTICES]; int notice_first, notice_count;
};

const char *evidence_name(evidence k) { return (unsigned)k < EVI_COUNT ? kinds[k].name : "unknown"; }

guard *guard_create(u64 secret, guard_rules rules) {
    guard *g = calloc(1, sizeof *g);
    if (!g) die("out of memory");
    g->rules = rules; g->rng = rng_seed(secret); g->next_id = 1;
    return g;
}
void guard_destroy(guard *g) { free(g); }
void guard_set_rules(guard *g, guard_rules rules) { g->rules = rules; }

void guard_tick(guard *g) {
    g->now += 1.0 / GUARD_HZ;
    for (int i = 0; i < GUARD_SLOTS; i++) {
        watch *w = &g->slot[i];
        if (!w->used) continue;
        w->inputs = minf(w->inputs + 1, INPUT_BURST);
        w->ahead = maxf(w->ahead - 1.02f, -60 * GUARD_HZ);          /* clocks drift, and silence may be caught up on */
        for (int k = 0; k < RATE_COUNT; k++) w->rate[k] = minf(w->rate[k] + rates[k].per_second / GUARD_HZ, rates[k].burst);
        if (++w->window < CLOCK_WINDOW) continue;
        if (w->ahead > CLOCK_WINDOW / 20) { guard_report(g, (u32)i, EVI_CLOCK, 1); w->ahead = 0; }
        if (w->flood > 100) guard_report(g, (u32)i, EVI_FLOOD, 1);
        w->window = w->flood = 0;
    }
}

/* --- records --- */

static void decay(const guard *g, guard_record *r) {
    const double hours = (g->now - r->seen) / 3600;
    if (hours <= 0) return;
    for (int k = 0; k < EVI_COUNT; k++) r->score[k] *= (float)exp2(-hours / (double)kinds[k].half_life);
    r->seen = g->now;
}
float guard_score(const guard_record *r) { float sum = 0; for (int k = 0; k < EVI_COUNT; k++) sum += r->score[k]; return sum; }

static int online(const guard *g, u32 record) {
    for (int i = 0; i < GUARD_SLOTS; i++) if (g->slot[i].used && g->slot[i].record == record) return i;
    return -1;
}
/* When full, the least suspicious player who is away makes room */
static u32 record_of(guard *g, const u8 key[GUARD_KEY]) {
    u32 best = 0; float low = INFINITY;
    for (u32 i = 0; i < GUARD_RECORDS; i++) {
        guard_record *r = &g->record[i];
        if (r->used && !memcmp(r->key, key, GUARD_KEY)) { decay(g, r); return i; }
        if (r->used && guard_score(r) >= low) continue;
        const float score = r->used ? guard_score(r) : -1;
        if (score < low && (!r->used || online(g, i) < 0)) { low = score; best = i; }
    }
    guard_record *r = &g->record[best];
    *r = (guard_record){ .used = 1, .id = g->next_id++, .seen = g->now };
    memcpy(r->key, key, GUARD_KEY);
    return best;
}

void guard_join(guard *g, u32 slot, const u8 key[GUARD_KEY], guard_role role) {
    if (slot >= GUARD_SLOTS) return;
    watch *w = &g->slot[slot];
    *w = (watch){ 0 };
    w->record = record_of(g, key);
    w->used = 1; w->role = role; w->inputs = INPUT_BURST; w->decoy_wait = GUARD_HZ * 60;
    for (int k = 0; k < RATE_COUNT; k++) w->rate[k] = rates[k].burst;
}
void guard_leave(guard *g, u32 slot) { if (slot < GUARD_SLOTS) g->slot[slot].used = 0; }

static void judge(guard *g, guard_record *r, int slot) {
    float hard = 0;
    for (int k = 0; k < EVI_COUNT; k++) if (kinds[k].hard) hard = maxf(hard, r->score[k]);
    const float sum = guard_score(r);
    const u8 v = hard >= PROVEN_AT ? VERDICT_PROVEN : sum >= CASE_AT ? VERDICT_CASE : sum >= SUSPECT_AT ? VERDICT_SUSPECT : VERDICT_CLEAR;
    if (v == r->verdict) return;
    if (g->notice_count == GUARD_NOTICES) { g->notice_first = (g->notice_first + 1) % GUARD_NOTICES; g->notice_count--; }
    g->notice[(g->notice_first + g->notice_count++) % GUARD_NOTICES] = (guard_notice){ .id = r->id, .slot = (u8)(slot < 0 ? 255 : slot), .verdict = v, .before = r->verdict };
    r->verdict = v;
}

void guard_report(guard *g, u32 slot, evidence kind, float times) {
    if (slot >= GUARD_SLOTS || (unsigned)kind >= EVI_COUNT || !(times > 0) || !g->rules.watch) return;
    watch *w = &g->slot[slot];
    if (!w->used || w->role != ROLE_PLAYER) return;     /* agents aim like machines because they are */
    guard_record *r = &g->record[w->record];
    decay(g, r);
    const float trust = r->cleared && !kinds[kind].hard ? 0.5f : 1;
    r->score[kind] = minf(r->score[kind] + kinds[kind].weight * times * trust, kinds[kind].cap);
    r->count[kind]++;
    judge(g, r, (int)slot);
}

verdict guard_verdict(const guard *g, u32 slot) { return slot < GUARD_SLOTS && g->slot[slot].used ? (verdict)g->record[g->slot[slot].record].verdict : VERDICT_CLEAR; }
int guard_must_kick(const guard *g, u32 slot) { return g->rules.kick_proven && guard_verdict(g, slot) == VERDICT_PROVEN; }
int guard_poll(guard *g, guard_notice *out) {
    if (!g->notice_count) return 0;
    *out = g->notice[g->notice_first];
    g->notice_first = (g->notice_first + 1) % GUARD_NOTICES; g->notice_count--;
    return 1;
}
const guard_record *guard_find(const guard *g, u32 id) {
    for (u32 i = 0; id && i < GUARD_RECORDS; i++) if (g->record[i].used && g->record[i].id == id) return &g->record[i];
    return 0;
}
void guard_clear(guard *g, u32 id) {
    guard_record *r = (guard_record *)guard_find(g, id);
    if (!r) return;
    memset(r->score, 0, sizeof r->score); memset(r->count, 0, sizeof r->count);
    r->cleared = 1;
    judge(g, r, online(g, (u32)(r - g->record)));
}

/* --- limits --- */

int guard_take_inputs(guard *g, u32 slot, int wanted) {
    if (slot >= GUARD_SLOTS || !g->slot[slot].used || wanted <= 0) return 0;
    watch *w = &g->slot[slot];
    const int n = mini(wanted, (int)w->inputs);
    w->inputs -= (float)n;
    w->ahead += (float)mini(wanted, 1000);
    return n;
}
int guard_take_command(guard *g, u32 slot, rate_class k) {
    if (slot >= GUARD_SLOTS || (unsigned)k >= RATE_COUNT || !g->slot[slot].used) return 0;
    watch *w = &g->slot[slot];
    if (w->rate[k] < 1) { w->flood = mini(w->flood + 1, 1 << 20); return 0; }
    w->rate[k] -= 1;
    return 1;
}
int guard_list(const guard *g, verdict at_least, u32 *ids, int max) {
    int n = 0;
    for (int v = VERDICT_PROVEN; v >= (int)at_least; v--)
        for (u32 i = 0; i < GUARD_RECORDS && n < max; i++) if (g->record[i].used && g->record[i].verdict == v) ids[n++] = g->record[i].id;
    return n;
}
float guard_wait(const guard *g, u32 slot, rate_class k) {
    if (slot >= GUARD_SLOTS || (unsigned)k >= RATE_COUNT || !g->slot[slot].used) return 0;
    return maxf(1 - g->slot[slot].rate[k], 0) / rates[k].per_second;
}
float guard_rewind_ms(float claimed, float rtt, float jitter, float interpolation) {
    if (!isfinite(claimed) || !isfinite(rtt) || !isfinite(jitter) || !isfinite(interpolation)) return 0;
    const float most = minf(maxf(rtt, 0) + 2 * maxf(jitter, 0) + maxf(interpolation, 0) + 1000.0f / GUARD_HZ, GUARD_REWIND_MS);
    return clampf(claimed, 0, most);
}

/* --- watching the view --- */

static float turn_between(float yaw0, float pitch0, float yaw1, float pitch1) {
    return acosf(clampf(v3_dot(look_dir(yaw0, pitch0), look_dir(yaw1, pitch1)), -1, 1));
}
static float error_to(vec3 eye, float yaw, float pitch, vec3 at) { return acosf(clampf(v3_dot(look_dir(yaw, pitch), v3_norm(v3_sub(at, eye))), -1, 1)); }

/* One chance to be caught following: something unseen has moved through 25 degrees. Standing still or running straight
 * away proves nothing. Returns 0 while undecided, 1 not followed, 2 the crosshair stayed on it most of the time. */
static int follows(chase *c, vec3 eye, vec3 at, float error) {
    const vec3 dir = v3_norm(v3_sub(at, eye));
    if (c->ticks++) c->turn += acosf(clampf(v3_dot(c->from, dir), -1, 1));
    c->from = dir; c->on += error < 2 * DEG_F;
    if (c->ticks < GUARD_HZ || c->turn < 25 * DEG_F) return 0;
    const int stayed = c->on * 10 > c->ticks * 7;
    *c = (chase){ 0 };
    return 1 + stayed;
}

static void watch_snaps(guard *g, u32 slot, watch *w, const aim_view *v, float error, float size) {
    const u32 now = w->at % HISTORY, last = (w->at - 1) % HISTORY, old = (w->at - 3) % HISTORY;
    const float moved = w->at ? turn_between(w->past[last].yaw, w->past[last].pitch, v->yaw, v->pitch) : 0;
    if (w->landed && (w->landed++ > 6 || v->target_id != w->past[last].id)) w->landed = 0;
    if (w->at >= HISTORY && v->target_id && error < size * 0.35f) {
        /* A hand slows down before the target and corrects after it. Software arrives in up to three ticks and stops. */
        const float jump = turn_between(w->past[old].yaw, w->past[old].pitch, w->past[last].yaw, w->past[last].pitch);
        const float far_ = maxf(5 * DEG_F, size * 3);
        /* whatever was near the crosshair before: the worst jump from far outside of what the server looks at */
        if (error_to(v->eye, w->past[old].yaw, w->past[old].pitch, v->target) > far_ && jump > far_ && moved < maxf(jump * 0.03f, 0.1f * DEG_F)) w->landed = 1;
    }
    w->past[now].yaw = v->yaw; w->past[now].pitch = v->pitch; w->past[now].error = error; w->past[now].id = v->target_id;
    /* The shot may leave with the jump, a moment before the stop shows */
    w->hit_ago = v->fired && v->hit ? 0 : mini(w->hit_ago + 1, 99);
    if (v->fired && v->target_id && v->target_id != w->shot_id) { w->shot_id = v->target_id; w->shots++; w->counted = 0; }     /* once per opponent */
    if (w->landed && w->hit_ago < 3) { w->snaps += !w->counted; w->counted = 1; w->landed = 0; w->hit_ago = 99; }
    if (w->shots >= SHOTS_JUDGED) {
        if (w->snaps * 3 >= w->shots) guard_report(g, slot, EVI_SNAP, (float)w->snaps * 3 / (float)w->shots);
        w->shots = w->snaps = 0;
    }
}

static void watch_reactions(guard *g, u32 slot, watch *w, const aim_view *v, float error, float size) {
    if (v->target_id != w->seen_id) { w->seen_id = v->target_id; w->hidden = w->counting = 0; }
    if (!v->target_id) return;
    if (!v->visible) { w->hidden++; w->counting = 0; return; }
    /* Steps out after at least a second, and the crosshair was not waiting there already */
    if (w->hidden >= GUARD_HZ) { w->counting = error > maxf(size * 2, 5 * DEG_F); w->exposed = 0; }
    w->hidden = 0;
    if (!w->counting) return;
    w->exposed++;
    if (v->fired && v->hit) { w->exposures++; w->quick += w->exposed <= GUARD_HZ / 10; w->counting = 0; }
    else if (w->exposed > GUARD_HZ * 2) { w->exposures++; w->counting = 0; }
    if (w->exposures >= EXPOSURES_JUDGED) {
        if (w->quick * 4 >= w->exposures) guard_report(g, slot, EVI_REACTION, (float)w->quick * 4 / (float)w->exposures);
        w->exposures = w->quick = 0;
    }
}

void guard_aim(guard *g, u32 slot, const aim_view *v) {
    if (slot >= GUARD_SLOTS || !g->slot[slot].used || !g->rules.watch) return;
    watch *w = &g->slot[slot];
    if (w->role != ROLE_PLAYER || !isfinite(v->yaw) || !isfinite(v->pitch)) return;
    const float dist = maxf(v3_dist(v->eye, v->target), 0.5f), size = atanf(v->radius / dist);
    const float error = v->target_id ? error_to(v->eye, v->yaw, v->pitch, v->target) : PI_F;
    watch_snaps(g, slot, w, v, error, size);
    watch_reactions(g, slot, w, v, error, size);
    if (!v->target_id || v->visible || v->known || v->target_id != w->follow_id) { w->follow_id = v->visible || v->known ? 0 : v->target_id; w->follow = (chase){ 0 }; }
    else if (w->hidden > 3 * GUARD_HZ) {
        const int end = follows(&w->follow, v->eye, v->target, error);
        w->chances += end > 0; w->followed += end == 2;
        /* Ears are good for a lucky one now and then */
        if (w->chances >= CHANCES_JUDGED) {
            if (w->followed * 3 >= w->chances) guard_report(g, slot, EVI_WALL_TRACK, (float)w->followed * 3 / (float)w->chances);
            w->chances = w->followed = 0;
        }
    }
    if (w->decoy.active && follows(&w->bait, v->eye, w->decoy.pos, error_to(v->eye, v->yaw, v->pitch, w->decoy.pos)) == 2) guard_report(g, slot, EVI_DECOY, 1);
    w->at++;
}

/* Bad lines go silent too, but do not land hits out of the backlog every time */
void guard_gap(guard *g, u32 slot, float gap_ms, int hits) {
    if (slot >= GUARD_SLOTS || !g->slot[slot].used || !(gap_ms > 300)) return;
    watch *w = &g->slot[slot];
    if (hits <= 0) { w->gaps = maxi(w->gaps - 1, 0); return; }
    if ((w->gaps += 2) < 8) return;
    w->gaps = 0;
    guard_report(g, slot, EVI_LAG_SWITCH, 1);
}

/* --- decoys --- */

const guard_decoy *guard_decoy_of(const guard *g, u32 slot) { return slot < GUARD_SLOTS && g->slot[slot].used && g->slot[slot].decoy.active ? &g->slot[slot].decoy : 0; }

/* Corners of a generous box around it, and where it will be in a moment */
static int out_of_sight(vec3 eye, vec3 at, vec3 step, guard_sight sight, void *user) {
    const vec3 ahead = v3_mad(at, step, GUARD_HZ * 0.5f);
    for (int i = 0; i < 6; i++) {
        const vec3 c = i & 1 ? ahead : at;
        if (sight(user, eye, v3(c.x + (i < 2 ? 0 : i < 4 ? 1.2f : -1.2f), c.y + (i < 2 ? 1.2f : 0.6f), c.z + (i < 2 ? 0 : i < 4 ? 1.2f : -1.2f)))) return 0;
    }
    return 1;
}

void guard_decoy_tick(guard *g, u32 slot, vec3 eye, guard_sight sight, void *user) {
    if (slot >= GUARD_SLOTS || !g->slot[slot].used) return;
    watch *w = &g->slot[slot];
    guard_decoy *d = &w->decoy;
    if (d->active) {
        d->pos = v3_add(d->pos, w->decoy_step);
        const float dist = v3_dist(eye, d->pos);
        if (--w->decoy_left > 0 && dist > 20 && dist < 200 && g->rules.decoys && ((w->decoy_left + (int)slot) % 6 || out_of_sight(eye, d->pos, w->decoy_step, sight, user))) return;
        d->active = 0; w->decoy_wait = GUARD_HZ * (int)rng_range(&g->rng, 20, 90);
        return;
    }
    if (!g->rules.decoys || !g->rules.watch || w->role != ROLE_PLAYER || guard_verdict(g, slot) < VERDICT_SUSPECT || --w->decoy_wait > 0) return;
    const float a = rng_range(&g->rng, 0, 2 * PI_F), r = rng_range(&g->rng, 35, 110), walk = rng_range(&g->rng, 1.5f, 4) / GUARD_HZ, side = rng_f(&g->rng) < 0.5f ? 1 : -1;
    const vec3 at = v3_add(eye, v3(cosf(a) * r, rng_range(&g->rng, -1.5f, 1), sinf(a) * r)), step = v3(-sinf(a) * walk * side, 0, cosf(a) * walk * side);
    w->decoy_wait = GUARD_HZ / 4;                       /* try another place soon */
    if (!out_of_sight(eye, at, step, sight, user)) return;
    *d = (guard_decoy){ .active = 1, .look = (u8)rng_below(&g->rng, 256), .pos = at, .yaw = atan2f(-step.x, -step.z) };
    w->decoy_step = step; w->decoy_left = GUARD_HZ * (int)rng_range(&g->rng, 15, 40);
    memset(&w->bait, 0, sizeof w->bait);
}

/* --- cases on paper --- */

int guard_case_json(const guard *g, u32 id, char *out, size_t size) {
    static const char *const words[] = { "clear", "suspect", "case", "proven" };
    const guard_record *r = guard_find(g, id);
    if (!r || !size) return 0;
    const int slot = online(g, (u32)(r - g->record));
    size_t n = 0;
    #define PUT(...) do { const int k_ = snprintf(out + n, size - n, __VA_ARGS__); if (k_ < 0 || (size_t)k_ >= size - n) { out[0] = 0; return 0; } n += (size_t)k_; } while (0)
    PUT("{\"player\":%u,\"slot\":%d,\"verdict\":\"%s\",\"score\":%.1f,\"cleared_before\":%s,\"evidence\":[", r->id, slot, words[r->verdict & 3], (double)guard_score(r), r->cleared ? "true" : "false");
    int first = 1;
    for (int k = 0; k < EVI_COUNT; k++) if (r->count[k]) {
        PUT("%s{\"kind\":\"%s\",\"times\":%u,\"score\":%.1f,\"impossible\":%s}", first ? "" : ",", kinds[k].name, r->count[k], (double)r->score[k], kinds[k].hard ? "true" : "false");
        first = 0;
    }
    PUT("]}");
    #undef PUT
    return (int)n;
}

typedef struct file_head { char magic[8]; u32 version, records, next_id, pad; double now; u64 check; } file_head;
static const char MAGIC[8] = { 'a', 's', 'm', 'g', 'u', 'a', 'r', 'd' };

int guard_save(const guard *g, const char *path) {
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp) return 0;
    file_head h = { .version = 1, .records = GUARD_RECORDS, .next_id = g->next_id, .now = g->now, .check = hash_bytes(g->record, sizeof g->record, 1) };
    memcpy(h.magic, MAGIC, 8);
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(g->record, sizeof g->record, 1, f) == 1 && !fflush(f) && !fsync(fileno(f));
    ok = !fclose(f) && ok && !rename(tmp, path);
    if (!ok) remove(tmp);
    return ok;
}
int guard_load(guard *g, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    file_head h; guard_record *r = malloc(sizeof g->record);
    if (!r) die("out of memory");
    int ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, MAGIC, 8) && h.version == 1 && h.records == GUARD_RECORDS && isfinite(h.now) && h.now >= 0
        && fread(r, sizeof g->record, 1, f) == 1 && h.check == hash_bytes(r, sizeof g->record, 1);
    fclose(f);
    for (int i = 0; ok && i < GUARD_RECORDS; i++) { ok = r[i].verdict <= VERDICT_PROVEN && isfinite(r[i].seen); for (int k = 0; k < EVI_COUNT; k++) ok = ok && isfinite(r[i].score[k]); }
    if (ok) { memcpy(g->record, r, sizeof g->record); g->now = h.now; g->next_id = h.next_id; memset(g->slot, 0, sizeof g->slot); }
    free(r);
    return ok;
}
