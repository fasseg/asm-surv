/* The camp where everybody begins: whoever stands there or walks to the first supplies comes to no harm, on any seed,
 * in a game of one's own and as a newcomer in a world that has been running for days. */
#include "sim/sim.h"
#include <stdio.h>
#define link unistd_link              /* sim.h has a type of that name */
#include <sys/wait.h>
#include <unistd.h>
#undef link

static content C;
static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("%s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); putchar('\n'); } } while (0)
enum { MINUTES = 5 * 60 * 60 };
static const u64 seeds[] = { 7, 6, 1, 42, 2, 3, 4, 5, 9, 77, 99, 100, 200, 300, 400, 500, 600, 700, 800, 1234, 31337, 12 };

static float from_camp(const sim *s, vec3 p) { const vec3 m = s->layout->pois[0].pos; return hypotf(p.x - m.x, p.z - m.z); }
static int threat(const sim *s, int i) { const creature *c = &s->creatures[i]; return c->used && c->mode != CM_DEAD && !c->raid && C.creatures[c->def].mind != MIND_PREY; }
static int kind_of(const char *id) { return content_find_creature(&C, id); }

/* Five minutes; walk: on a ring as wide as the first supplies lie, else standing still */
static void five_minutes(sim *s, u32 who, int walk, u64 seed, const char *what) {
    sim_input in[2] = { 0 };                     /* the second is who comes late */
    const player *p = &s->players[who];
    const vec3 m = s->layout->pois[0].pos;
    float health = 100, toxins = 0, radiation = 0, cold = 37, hot = 37, near = 1e9f;
    for (int t = 0; t < MINUTES; t++) {
        const float a = (float)t * 2.5f / 60 / 38;
        if (walk) { in[who].yaw = atan2f(p->body.pos.x - m.x - 38 * cosf(a), p->body.pos.z - m.z - 38 * sinf(a)); in[who].move_z = -1; }
        sim_tick(s, in, 2, 0, 0);
        health = minf(health, p->life.health); toxins = maxf(toxins, p->life.toxicity); radiation = maxf(radiation, p->life.radiation);
        cold = minf(cold, p->life.body_temp); hot = maxf(hot, p->life.body_temp);
        if (t % 10 == 0) for (int i = 0; i < s->creature_top; i++) if (threat(s, i)) near = minf(near, from_camp(s, s->creatures[i].body.pos));
    }
    CHECK(health >= 100 && toxins <= 0 && radiation <= 0 && cold > 35 && hot < 39 && near > CAMP_SAFE - 1.5f, "seed %llu, %s: health %.1f, toxins %.1f, radiation %.1f, body %.1f to %.1f, a threat %.1f m from the middle",
          (unsigned long long)seed, what, (double)health, (double)toxins, (double)radiation, (double)cold, (double)hot, (double)near);
}

/* Somebody comes into a world that is on, in the worst of weathers */
static void late(sim *s, u64 seed, weather_kind w, double day) {
    s->time = day * DAY_SECONDS;
    weather_force(&s->weather, w, 400);
    const u8 id[32] = { 9 };
    const int who = sim_player_join(s, id, "Late");
    CHECK(who > 0, "no way in");
    if (who <= 0) return;
    char what[64];
    snprintf(what, sizeof what, "a newcomer in %s", weather_names[w]);
    five_minutes(s, (u32)who, 1, seed, what);
}

/* One that is in the camp all the same, from an older file, leaves; one that is shot from there runs; raiders come */
static void rules(void) {
    sim *s = sim_create(&C, 7, MAP_REGION, 0);
    const vec3 m = s->layout->pois[0].pos;
    const int wolf = creature_spawn(s, kind_of("wolf"), v3(m.x + 25, terrain_height(s->ground, m.x + 25, m.z) + 0.2f, m.z), 0);
    for (int t = 0; t < 60 * 60; t++) sim_tick(s, 0, 0, 0, 0);
    CHECK(s->players[0].life.health >= 100, "bitten by a wolf that should have left");
    CHECK(!s->creatures[wolf].used || from_camp(s, s->creatures[wolf].body.pos) > CAMP_SAFE - 1.5f, "still %.1f m from the middle", (double)from_camp(s, s->creatures[wolf].body.pos));
    static const char *const kinds[] = { "scavenger", "bear", "mutant", "drone_scout" };
    for (int k = 0; k < (int)COUNT(kinds); k++) {
        const vec3 at = v3(m.x, terrain_height(s->ground, m.x, m.z + CAMP_SAFE + 8) + 0.2f, m.z + CAMP_SAFE + 8);
        const int c = creature_spawn(s, kind_of(kinds[k]), at, 0);
        creature_damage(s, (u32)c, 1, DMG_BULLET, s->players[0].body.pos, 0);
        CHECK(s->creatures[c].mode == CM_FLEE, "%s: mode %d", kinds[k], s->creatures[c].mode);
        s->creatures[c].hp = 0.1f;
        creature_damage(s, (u32)c, 100, DMG_BULLET, s->players[0].body.pos, 0);
    }
    const int raider = creature_spawn(s, kind_of("scavenger"), v3(m.x + 20, terrain_height(s->ground, m.x + 20, m.z) + 0.2f, m.z), 1);
    for (int t = 0; t < 30 * 60; t++) sim_tick(s, 0, 0, 0, 0);
    CHECK(s->players[0].life.health < 100 && from_camp(s, s->creatures[raider].body.pos) < CAMP_SAFE, "a raid is a raid, in the camp too: health %.0f", (double)s->players[0].life.health);
    sim_destroy(s);
}

/* Once the first ten minutes are over the weather is everybody's again */
static void after(void) {
    sim *s = sim_create(&C, 1234, MAP_REGION, 0);
    s->tick = NEWCOMER_TICKS;
    weather_force(&s->weather, WEATHER_ACID_RAIN, 400);
    for (int t = 0; t < 120 * 60; t++) sim_tick(s, 0, 0, 0, 0);
    CHECK(s->players[0].life.health < 95 && s->players[0].life.toxicity > 5, "health %.0f, toxins %.0f", (double)s->players[0].life.health, (double)s->players[0].life.toxicity);
    sim_destroy(s);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    enum { HANDS = 4 };                          /* so many worlds at once: they have nothing to do with each other */
    pid_t hand[HANDS];
    for (int h = 0; h < HANDS; h++) if (!(hand[h] = fork())) {
        if (h == 0) { rules(); after(); }
        for (int k = h; k < (int)COUNT(seeds); k += HANDS) {
            sim *s = sim_create(&C, seeds[k], MAP_REGION, 0);
            five_minutes(s, 0, 0, seeds[k], "standing");
            sim_destroy(s);
            if (k >= 8) continue;
            s = sim_create(&C, seeds[k], MAP_REGION, 0);
            five_minutes(s, 0, 1, seeds[k], "walking");
            sim_go_online(s);
            static const struct { weather_kind kind; double day; } worst[] = { { WEATHER_ACID_RAIN, 13.2 }, { WEATHER_BLIZZARD, 19.7 }, { WEATHER_DUST_STORM, 7.2 }, { WEATHER_FLOOD, 13.7 } };
            late(s, seeds[k], worst[k % 4].kind, worst[k % 4].day);
            sim_destroy(s);
        }
        fflush(stdout);
        _exit(failures != 0);
    }
    for (int h = 0; h < HANDS; h++) { int status = 1; waitpid(hand[h], &status, 0); failures += status != 0; }
    printf(failures ? "camp: FAILED\n" : "camp: ok, %d seeds\n", (int)COUNT(seeds));
    return failures != 0;
}
