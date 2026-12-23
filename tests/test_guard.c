/* Cheat protection. The players here are models: they show that the maths separates clear cases and that ordinary play
 * stays clean, not how often real people would be suspected. */
#include "guard/guard.h"
#include <stdlib.h>
#include <sys/stat.h>

static int g_failed;
#define CHECK(x, ...) do { if (!(x)) { printf("%s:%d: %s: ", __FILE__, __LINE__, #x); printf(__VA_ARGS__); printf("\n"); g_failed++; } } while (0)
#define DEG (PI_F / 180)
static const guard_rules ON = { .watch = 1, .decoys = 1, .kick_proven = 1 };

static guard *fresh(u64 seed) { guard *g = guard_create(seed, ON); u8 key[GUARD_KEY] = { (u8)seed, 7 }; guard_join(g, 0, key, ROLE_PLAYER); return g; }
static u32 id0(const guard *g) { for (u32 i = 1; i < 10; i++) if (guard_find(g, i)) return i; return 0; }
static const guard_record *rec(const guard *g) { return guard_find(g, id0(g)); }

/* --- a hand on a mouse --- */
typedef struct person {
    float react, flick, miss, tremor;               /* seconds, seconds, share of the way, radians */
    enum { FAIR, SNAPS, INSTANT, WALLS, SMOOTH } way;
} person;
typedef struct hand { float yaw, pitch, from_yaw, from_pitch, to_yaw, to_pitch; float t, wait; int moving; } hand;

static float gauss(rng *r) { float s = 0; for (int i = 0; i < 6; i++) s += rng_f(r); return (s - 3) * 1.41f; }
static float ease(float t) { t = clampf(t, 0, 1); return t * t * t * (10 + t * (6 * t - 15)); }

/* Fights one opponent after another who step out of cover, run about and vanish again */
static void play(guard *g, u32 slot, person who, float hours, u64 seed) {
    rng r = rng_seed(seed);
    hand h = { 0 };
    const vec3 eye = v3(0, 1.7f, 0);
    const int ticks = (int)(hours * 3600 * GUARD_HZ);
    float a = 0, speed = 0, dist = 20; int left = 0, visible = 0, cool = 0, since = 0; u32 id = 1;
    float heard = 0;
    for (int i = 0; i < ticks; i++) {
        guard_tick(g);
        if (--left <= 0) {
            visible = !visible;
            if (!visible) { id++; a = h.yaw + rng_range(&r, -1.8f, 1.8f); dist = rng_range(&r, 8, 60); }
            speed = rng_range(&r, -5, 5) / dist; left = (int)(rng_range(&r, visible ? 0.8f : 1.5f, visible ? 4 : 9) * GUARD_HZ);
            since = 0; h.moving = 0; h.wait = maxf(who.react * (1 + 0.25f * gauss(&r)), 0.13f);
        }
        since++; a += speed / GUARD_HZ;
        const vec3 at = v3(eye.x - sinf(a) * dist, eye.y - 0.6f, eye.z - cosf(a) * dist);
        const vec3 d = v3_norm(v3_sub(at, eye)); const float want_yaw = atan2f(-d.x, -d.z), want_pitch = asinf(d.y), size = atanf(0.35f / dist);
        const float off = remainderf(want_yaw - h.yaw, 2 * PI_F);
        const int aims = visible || who.way == WALLS;
        if (who.way == SNAPS && visible && since > 14) { h.yaw = want_yaw; h.pitch = want_pitch; }
        else if (who.way == INSTANT && visible && since > 2) { h.yaw += off * 0.6f; h.pitch += (want_pitch - h.pitch) * 0.6f; }
        else if (who.way == WALLS && !visible) { h.yaw += off * 0.2f + gauss(&r) * who.tremor; h.pitch += (want_pitch - h.pitch) * 0.2f; }
        else if (who.way == SMOOTH && visible && since > 12) { h.yaw += off * 0.12f + gauss(&r) * who.tremor; h.pitch += (want_pitch - h.pitch) * 0.12f; }
        else {
            /* waits, throws the view over, misses a little, corrects. Unseen opponents are only heard: roughly there */
            const float ty = want_yaw + (aims ? speed * who.react * 0.7f : heard), tp = want_pitch;
            if (h.moving) {
                h.t += 1.0f / GUARD_HZ / who.flick;
                h.yaw = h.from_yaw + (h.to_yaw - h.from_yaw) * ease(h.t); h.pitch = h.from_pitch + (h.to_pitch - h.from_pitch) * ease(h.t);
                if (h.t >= 1) { h.moving = 0; h.wait = who.react * rng_range(&r, 0.3f, 0.7f); }
            } else if ((h.wait -= 1.0f / GUARD_HZ) <= 0) {
                heard = gauss(&r) * 6 * DEG;            /* every time a new guess from the sound */
                const float gap = remainderf(ty - h.yaw, 2 * PI_F);
                h.moving = 1; h.t = 0; h.from_yaw = h.yaw; h.from_pitch = h.pitch;
                h.to_yaw = h.yaw + gap * (1 + who.miss * gauss(&r)); h.to_pitch = h.pitch + (tp - h.pitch) * (1 + who.miss * gauss(&r));
            }
        }
        const float yaw = h.yaw + gauss(&r) * who.tremor * (who.way == SNAPS ? 0 : 1), pitch = h.pitch + gauss(&r) * who.tremor * (who.way == SNAPS ? 0 : 1);
        const float error = acosf(clampf(v3_dot(look_dir(yaw, pitch), d), -1, 1));
        const int fire = visible && cool-- <= 0 && error < size * 1.6f, hit = fire && error < size;
        if (fire) cool = 14;
        /* the server tells of nobody who is further than this from the crosshair */
        const int near = error < 0.35f;
        guard_aim(g, slot, &(aim_view){ .yaw = yaw, .pitch = pitch, .eye = eye, .target = near ? at : v3(0, 0, 0), .radius = near ? 0.35f : 0, .target_id = near ? id : 0, .visible = (u8)(near && visible), .fired = (u8)fire, .hit = (u8)hit });
    }
}

static void test_people(void) {
    const char *const more = getenv("GUARD_HOURS");     /* longer runs by hand */
    const float hours = more ? strtof(more, 0) : 1.5f;
    const struct { const char *name; person who; float hours; int seeds, least, most; } all[] = {
        { "beginner",    { 0.38f, 0.30f, 0.16f, 0.0025f, FAIR }, 0, 6, 0, VERDICT_CLEAR },
        { "average",     { 0.27f, 0.20f, 0.09f, 0.0015f, FAIR }, 0, 6, 0, VERDICT_CLEAR },
        { "brilliant",   { 0.17f, 0.10f, 0.04f, 0.0008f, FAIR }, 0, 6, 0, VERDICT_CLEAR },
        { "sharp ears", { 0.22f, 0.15f, 0.03f, 0.0010f, FAIR }, 0, 6, 0, VERDICT_CLEAR },
        { "snapping",    { 0.27f, 0.20f, 0.09f, 0.0015f, SNAPS }, 0.75f, 3, VERDICT_SUSPECT, VERDICT_CASE },
        { "instant",     { 0.27f, 0.20f, 0.09f, 0.0015f, INSTANT }, 0.75f, 3, VERDICT_SUSPECT, VERDICT_CASE },
        { "sees all",    { 0.27f, 0.20f, 0.09f, 0.0015f, WALLS }, 0.75f, 3, VERDICT_SUSPECT, VERDICT_CASE } };
    for (int k = 0; k < (int)COUNT(all); k++) for (int s = 0; s < all[k].seeds; s++) {
        guard *g = fresh((u64)(k * 100 + s + 1));
        play(g, 0, all[k].who, all[k].who.way == FAIR ? hours : all[k].hours, (u64)(k * 977 + s * 31 + 5));
        const guard_record *r = rec(g);
        CHECK(r->verdict >= all[k].least && r->verdict <= all[k].most, "%s, run %d: verdict %d, score %.1f", all[k].name, s, r->verdict, (double)guard_score(r));
        if (all[k].who.way == FAIR) CHECK(guard_score(r) < 1, "%s, run %d: score %.1f", all[k].name, s, (double)guard_score(r));
        if (!s) printf("  %-10s snap %u, reaction %u, hidden %u, score %.1f\n", all[k].name, r->count[EVI_SNAP], r->count[EVI_REACTION], r->count[EVI_WALL_TRACK], (double)guard_score(r));
        guard_destroy(g);
    }
}

/* Always looks 30 degrees away, jumps onto the next opponent, hits, looks away: he comes from further off than the server
 * tells the guard of anybody. And the same for whoever throws the view over in a sixth of a second, as hands do. */
static void test_far_snaps(void) {
    for (int by_hand = 0; by_hand < 2; by_hand++) {
        guard *g = fresh(77);
        const vec3 eye = v3(0, 1.7f, 0);
        for (int i = 0; i < 60 * GUARD_HZ * 5; i++) {
            guard_tick(g);
            const int beat = i % 90;
            const u32 id = 1 + (u32)(i / 90);
            const float side = (float)(id % 7) * 0.8f + (float)i * 0.003f, away = 0.52f;
            const vec3 at = v3(-sinf(side) * 15, 1.1f, -cosf(side) * 15);
            const float left = beat < 40 || beat >= 60 ? 1 : by_hand ? 1 - ease((float)(beat - 40) / 10) : 0, yaw = side + away * left, pitch = asinf(v3_norm(v3_sub(at, eye)).y) * (1 - left);
            const float error = acosf(clampf(v3_dot(look_dir(yaw, pitch), v3_norm(v3_sub(at, eye))), -1, 1));
            const int near = error < 0.35f, fire = beat == (by_hand ? 52 : 40);
            guard_aim(g, 0, &(aim_view){ .yaw = yaw, .pitch = pitch, .eye = eye, .target = near ? at : v3(0, 0, 0), .radius = near ? 0.4f : 0, .target_id = near ? id : 0, .visible = (u8)near, .fired = (u8)fire, .hit = (u8)fire });
        }
        const u32 n = rec(g)->count[EVI_SNAP];
        if (by_hand) CHECK(!n, "a hand, %u", n); else CHECK(n >= 3, "software, %u", n);
        guard_destroy(g);
    }
}

static void test_clock(void) {
    guard *g = fresh(1); int got = 0;
    /* twice the speed for a minute gains nothing but the burst */
    for (int i = 0; i < 3600; i++) { guard_tick(g); got += guard_take_inputs(g, 0, 2); }
    CHECK(got <= 3600 + 15, "%d", got); CHECK(rec(g)->count[EVI_CLOCK] >= 5, "%u", rec(g)->count[EVI_CLOCK]);
    guard_destroy(g);
    /* a bad line delivers the same inputs in lumps, a clock runs 0.1% fast: neither is evidence */
    g = fresh(2); got = 0; int due = 0; rng r = rng_seed(3); int next = 0;
    for (int i = 0; i < 60 * 600; i++) { guard_tick(g); due += 1 + (i % 1000 == 0); if (i >= next) { got += guard_take_inputs(g, 0, due); due = 0; next = i + 1 + (int)rng_below(&r, 14); } }
    CHECK(rec(g)->count[EVI_CLOCK] == 0, "%u", rec(g)->count[EVI_CLOCK]); CHECK(got > 60 * 600 * 99 / 100, "%d", got);
    /* a freeze of ten seconds, everything afterwards at once */
    for (int i = 0; i < 600; i++) guard_tick(g);
    CHECK(guard_take_inputs(g, 0, 600) <= 15, "backlog"); for (int i = 0; i < 700; i++) { guard_tick(g); guard_take_inputs(g, 0, 1); }
    CHECK(rec(g)->count[EVI_CLOCK] == 0, "%u", rec(g)->count[EVI_CLOCK]);
    CHECK(!guard_take_inputs(g, 0, -5) && !guard_take_inputs(g, 500, 1) && !guard_take_inputs(g, 1, 1), "bad arguments");
    guard_destroy(g);
}

static void test_limits(void) {
    guard *g = fresh(4); int ok = 0;
    for (int i = 0; i < 600; i++) { guard_tick(g); for (int k = 0; k < 10; k++) ok += guard_take_command(g, 0, RATE_BUILD); }
    CHECK(ok <= 30 + 12 * 10 + 1, "%d", ok);
    ok = 0;
    for (int i = 0; i < 600; i++) { guard_tick(g); ok += guard_take_command(g, 0, RATE_SHOW); }
    CHECK(ok >= 10 && ok <= 5 + 10 + 1, "emotes: %d", ok);
    for (int i = 0; i < 10; i++) guard_tick(g);
    CHECK(rec(g)->count[EVI_FLOOD] >= 1, "%u", rec(g)->count[EVI_FLOOD]);
    CHECK(guard_rewind_ms(900, 40, 2, 100) < 165, "claims more than was measured");
    CHECK(guard_rewind_ms(900, 2000, 500, 100) == GUARD_REWIND_MS, "cap");
    CHECK(guard_rewind_ms(NAN, 40, 2, 100) == 0 && guard_rewind_ms(-5, 40, 2, 100) == 0, "nonsense");
    guard_destroy(g);
}

static void test_verdicts(void) {
    guard *g = fresh(5); guard_notice n; int last = -1;
    /* one statistical kind alone never makes a case, however often */
    for (int k = EVI_CLOCK; k < EVI_COUNT; k++) { guard_clear(g, id0(g)); for (int i = 0; i < 500; i++) guard_report(g, 0, (evidence)k, 3); CHECK(guard_verdict(g, 0) < VERDICT_CASE, "%s alone", evidence_name((evidence)k)); }
    guard_report(g, 0, EVI_SNAP, 10); CHECK(guard_verdict(g, 0) == VERDICT_CASE && !guard_must_kick(g, 0), "two kinds");
    while (guard_poll(g, &n)) last = n.verdict;
    CHECK(last == VERDICT_CASE, "%d", last);
    guard_clear(g, id0(g)); CHECK(guard_verdict(g, 0) == VERDICT_CLEAR, "cleared");
    for (int i = 0; i < 4; i++) guard_report(g, 0, EVI_IMPOSSIBLE, 1);
    CHECK(!guard_must_kick(g, 0), "four may be a bug"); guard_report(g, 0, EVI_IMPOSSIBLE, 1); CHECK(guard_must_kick(g, 0), "five");
    char line[2048]; CHECK(guard_case_json(g, id0(g), line, sizeof line) > 0 && strstr(line, "impossible_command") && !strchr(line, '\n'), "%s", line);
    CHECK(!guard_case_json(g, id0(g), line, 20) && !line[0], "short buffer");
    /* survives leaving and a restart */
    mkdir("build", 0755); mkdir("build/tests", 0755);
    CHECK(guard_save(g, "build/tests/guard.bin"), "save"); const u32 id = id0(g); guard_destroy(g);
    g = guard_create(9, ON); CHECK(guard_load(g, "build/tests/guard.bin"), "load");
    const u8 key[GUARD_KEY] = { 5, 7 }; guard_join(g, 3, key, ROLE_PLAYER); CHECK(guard_must_kick(g, 3) && guard_find(g, id), "still known");
    FILE *f = fopen("build/tests/guard.bin", "r+b"); fseek(f, 300, SEEK_SET); fputc(0x5a, f); fclose(f);
    CHECK(!guard_load(g, "build/tests/guard.bin") && guard_must_kick(g, 3), "damaged file changes nothing");
    /* wardens aim like machines */
    const u8 agent[GUARD_KEY] = { 99 }; guard_join(g, 4, agent, ROLE_WARDEN); guard_report(g, 4, EVI_SNAP, 100); CHECK(guard_verdict(g, 4) == VERDICT_CLEAR, "warden");
    /* more strangers than room: the proven one stays */
    for (u32 i = 0; i < GUARD_RECORDS + 50; i++) { u8 k[GUARD_KEY] = { 1 }; memcpy(k + 4, &i, 4); guard_join(g, 7, k, ROLE_PLAYER); }
    guard_leave(g, 3); guard_join(g, 3, key, ROLE_PLAYER); CHECK(guard_must_kick(g, 3), "forgotten");
    guard_destroy(g); remove("build/tests/guard.bin");
}

static int wall(void *user, vec3 a, vec3 b) { (void)a; (void)b; return *(int *)user; }
static void test_decoys(void) {
    guard *g = fresh(6); int open = 0; const vec3 eye = v3(0, 2, 0);
    for (int i = 0; i < 60 * 200; i++) { guard_tick(g); guard_decoy_tick(g, 0, eye, wall, &open); CHECK(!guard_decoy_of(g, 0), "for the innocent"); }
    guard_report(g, 0, EVI_SNAP, 2);
    int seen = 0, i = 0;
    /* looks elsewhere: nothing happens. Then follows it: evidence */
    for (; i < 60 * 1200; i++) {
        guard_tick(g); guard_decoy_tick(g, 0, eye, wall, &open);
        const guard_decoy *d = guard_decoy_of(g, 0); aim_view v = { .eye = eye, .yaw = sinf((float)i * 0.01f), .radius = 0.4f };
        if (d) { seen++; if (i > 60 * 600) { const vec3 to = v3_norm(v3_sub(d->pos, eye)); v.yaw = atan2f(-to.x, -to.z); v.pitch = asinf(to.y); } }
        guard_aim(g, 0, &v);
        if (i == 60 * 600) CHECK(seen > 0 && rec(g)->count[EVI_DECOY] == 0, "seen %d, evidence %u", seen, rec(g)->count[EVI_DECOY]);
    }
    CHECK(rec(g)->count[EVI_DECOY] > 0, "followed");
    /* the moment it could be seen, it is gone */
    for (i = 0; i < 60 * 300 && !guard_decoy_of(g, 0); i++) { guard_tick(g); guard_decoy_tick(g, 0, eye, wall, &open); }
    open = 1; for (i = 0; i < 7; i++) guard_decoy_tick(g, 0, eye, wall, &open);
    CHECK(!guard_decoy_of(g, 0), "visible decoy");
    guard_destroy(g);
}

static void test_garbage(void) {
    guard *g = fresh(8); rng r = rng_seed(8);
    for (int i = 0; i < 300000; i++) {
        aim_view v; u32 raw[sizeof v / 4]; for (int k = 0; k < (int)COUNT(raw); k++) raw[k] = rng_u32(&r) >> (rng_below(&r, 3) * 8); memcpy(&v, raw, sizeof raw);
        guard_tick(g); guard_aim(g, rng_below(&r, 130), &v); guard_gap(g, rng_below(&r, 130), v.radius, (int)raw[0]); guard_report(g, raw[1], (evidence)(raw[2] % 12), v.radius);
        if (i % 1000 == 0) for (u32 id = 1; id < 3; id++) { const guard_record *q = guard_find(g, id); if (q) CHECK(isfinite(guard_score(q)), "score"); }
    }
    guard_destroy(g);
}

int main(void) {
    test_clock(); test_limits(); test_verdicts(); test_decoys(); test_garbage(); test_far_snaps(); test_people();
    printf("test_guard: %d failures\n", g_failed);
    return g_failed != 0;
}
