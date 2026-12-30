/* Life in the dry basin (MAP_DRY): its weather never harms a bare body, nothing hunts a newcomer, the kit and the land feed
 * them, and everything the game has can be got there. Real content; the worlds are asked where their start, their water
 * and their grounds are, so another terrain for the basin is held to the same.
 * DRY_LIFE_ONLY=weather|body|land|reach|days|foes runs one part. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"
#include <sys/mman.h>
#define link unistd_link                   /* sim.h has a link of its own */
#include <sys/wait.h>
#include <unistd.h>
#undef link

#define YEAR (4.0 * SEASON_DAYS * DAY_SECONDS)
/* What hud.c shows no sign of: inside it nobody is hurt (35, 39), woken (35.5, 39), slowed (34) or kept from sleep (38.8) */
#define BODY_LOW 35.6f
#define BODY_HIGH 38.4f

/* Each case in a process of its own: they take a while, and the simulation keeps scratch memory between its ticks.
 * What a case has measured it leaves in memory shared with them */
static float *shared_floats(int n) {
    float *v = mmap(0, sizeof(float) * (size_t)n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (v == MAP_FAILED) { printf("no shared memory\n"); exit(1); }
    return v;
}
static void in_parallel(void (*run)(int), int n) {
    pid_t kids[16];
    fflush(stdout);
    for (int i = 0; i < n; i++) { kids[i] = fork(); if (!kids[i]) { g_fails = 0; run(i); fflush(stdout); _exit(mini(g_fails, 100)); } }
    for (int i = 0; i < n; i++) {
        int status = 0;
        if (kids[i] < 0 || waitpid(kids[i], &status, 0) < 0 || !WIFEXITED(status)) { CHECK(0, "case %d did not end well", i); continue; }
        g_fails += WEXITSTATUS(status);
    }
}

static float flat_dist_to(vec3 a, vec3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static int wanted(const char *part) { const char *only = getenv("DRY_LIFE_ONLY"); return !only || !strcmp(only, part); }

/* --- the weather's dice --- */

static void test_weather(void) {
    CHECK(!strcmp(season_name(MAP_DRY, SEASON_THAW), "Bloom") && !strcmp(season_name(MAP_DRY, SEASON_SCORCH), "Scorch") && !strcmp(season_name(MAP_DRY, SEASON_STORM), "Rains") && !strcmp(season_name(MAP_DRY, SEASON_FROST), "Cool"));
    for (int k = 0; k < SEASON_COUNT; k++) CHECK(season_name(MAP_REGION, (season)k) == season_names[k]);
    for (u64 seed = 1; seed <= 5; seed++) {
        rng r = rng_seed(seed); weather w; weather_begin(&w, &r, MAP_DRY);
        CHECK(w.map == MAP_DRY);
        long ticks[SEASON_COUNT][WEATHER_KIND_COUNT] = { 0 }, all[SEASON_COUNT] = { 0 }; float flood = 0, dust_longest = 0, dust_now = 0;
        const float dt = 0.5f;
        for (double s = 0; s < 10 * YEAR; s += dt) {
            weather_tick(&w, &r, s, dt);
            ticks[w.season][w.kind]++; all[w.season]++;
            flood = maxf(flood, w.flood);
            dust_now = w.dust > 0.3f ? dust_now + dt : 0; dust_longest = maxf(dust_longest, dust_now);     /* heat has a haze of 0.12 */
            CHECK(w.kind != WEATHER_BLIZZARD && w.kind != WEATHER_FLOOD && w.kind != WEATHER_ACID_RAIN && w.next != WEATHER_BLIZZARD && w.next != WEATHER_FLOOD && w.next != WEATHER_ACID_RAIN,
                  "seed %llu, day %d: %s", (unsigned long long)seed, day_index(s), weather_names[w.kind]);
            CHECK(w.snow == 0 && w.acid == 0, "seed %llu: snow %f, acid %f", (unsigned long long)seed, (double)w.snow, (double)w.acid);
            if (g_fails > 20) return;
        }
        CHECK(flood == 0, "seed %llu: the water rose by %.2f m", (unsigned long long)seed, (double)flood);
        long sum[WEATHER_KIND_COUNT] = { 0 }, total = 0;
        for (int k = 0; k < SEASON_COUNT; k++) for (int i = 0; i < WEATHER_KIND_COUNT; i++) { sum[i] += ticks[k][i]; total += ticks[k][i]; }
#define SHARE(k, i) ((double)ticks[k][i] / (double)all[k])
        if (seed == 1) for (int k = 0; k < SEASON_COUNT; k++) {
            printf("  dry %-7s", season_name(MAP_DRY, (season)k));
            for (int i = 0; i < WEATHER_KIND_COUNT; i++) if (sum[i]) printf(" %s %.0f%%", weather_names[i], SHARE(k, i) * 100);
            printf("\n");
        }
        /* Fair most of the time, rain for the collectors in its season and a little in the first, dust seldom and short, heat only in the Scorch */
        CHECK(sum[WEATHER_CLEAR] + sum[WEATHER_OVERCAST] > total * 3 / 4, "seed %llu: fair %ld of %ld", (unsigned long long)seed, sum[WEATHER_CLEAR] + sum[WEATHER_OVERCAST], total);
        CHECK(SHARE(SEASON_STORM, WEATHER_RAIN) > 0.25 && SHARE(SEASON_THAW, WEATHER_RAIN) > 0.03 && SHARE(SEASON_THAW, WEATHER_RAIN) < SHARE(SEASON_STORM, WEATHER_RAIN) / 2, "seed %llu: rain", (unsigned long long)seed);
        CHECK(sum[WEATHER_DUST_STORM] > 0 && sum[WEATHER_DUST_STORM] < total / 100 && dust_longest < 150, "seed %llu: dust %ld of %ld, the longest %.0f s", (unsigned long long)seed, sum[WEATHER_DUST_STORM], total, (double)dust_longest);
        CHECK(ticks[SEASON_SCORCH][WEATHER_HEAT_WAVE] && SHARE(SEASON_SCORCH, WEATHER_HEAT_WAVE) < 0.2, "seed %llu: heat", (unsigned long long)seed);
        /* the last weather of a season may run into the next: its first hours */
        CHECK(SHARE(SEASON_STORM, WEATHER_HEAT_WAVE) < 0.01 && !ticks[SEASON_THAW][WEATHER_HEAT_WAVE] && !ticks[SEASON_FROST][WEATHER_HEAT_WAVE], "seed %llu: heat out of season", (unsigned long long)seed);
#undef SHARE
        /* Called by the console it comes, and still nothing rises */
        weather_force(&w, WEATHER_FLOOD, 500); for (int i = 0; i < 3000; i++) weather_tick(&w, &r, 100, 0.1f);
        CHECK(w.kind == WEATHER_FLOOD && w.rain > 0.9f && w.flood == 0, "forced flood %f", (double)w.flood);
    }
}

/* --- the body --- */

static terrain *flat_savanna(u64 seed) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) exit(1);
    t->seed = seed; t->map = MAP_DRY;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = 10; t->splat[i] = 15u << 4 * GROUND_DUST; t->biome[i] = BIOME_SAVANNA; }
    return t;
}

/* A whole year of the basin's own weather on four bare bodies that drink: one stands, one works as hard as anybody can, one
 * goes into the water every ten minutes, one never leaves it */
enum { STANDS, WORKS, SWIMS, WADES, BODIES, BODY_SEEDS = 5, BODY_OUT = BODIES * 2 + 6 };
static const char *const body_names[BODIES] = { "standing still", "working hard", "after a swim every ten minutes", "in the water all year" };
static float *body_out;
static void body_year(int index) {
    const u64 seed = (u64)index + 1;
    float low[BODIES], high[BODIES], air_low = 1e9f, air_high = -1e9f, driest = 100;
    float grit = 0, peak = 0, storm = 0, haze = 0, lungs = 0;      /* what the dust in the air costs a body in the open, one storm at a time */
    for (int k = 0; k < BODIES; k++) { low[k] = 99; high[k] = 0; }
    sim *s = sim_create_on(&C, seed, flat_savanna(seed));
    crowd(s, BODIES);
    s->layout->poi_count = s->layout->node_count = s->layout->loot_count = 0;                /* no camp whose weather spares anybody */
    rng dice = rng_seed(seed);
    weather_begin(&s->weather, &dice, MAP_DRY);
    const vec3 at = ground_at(s, 300, 300);
    for (u32 k = 0; k < BODIES; k++) {
        player *p = &s->players[k];
        p->body.pos = v3_add(at, v3((float)k * 3, 0.05f, 0)); p->body.vel = v3(0, 0, 0);
        p->life = (survival){ .health = 100, .stamina = 100, .food = 90, .water = 90, .body_temp = 37 };
    }
    s->time = 0;
    for (long t = 0; (double)t * (double)SIM_DT < YEAR; t++) {
        weather_tick(&s->weather, &dice, s->time, SIM_DT);
        for (u32 k = 0; k < BODIES; k++) {
            player *p = &s->players[k]; survival *l = &p->life;
            driest = minf(driest, l->water);
            l->health = 100; l->food = 90;
            if (l->water < 60) l->water = 90;                                       /* they drink */
            p->sprinting = k == WORKS;
            if (k == WADES || (k == SWIMS && t % (600 * SIM_HZ) == 0)) l->wetness = 100;
        }
        s->event_count = 0;
        survival_tick(s);
        s->tick++; s->time += (double)SIM_DT;
        if (s->weather.dust > 0.01f) { grit += 100 - s->players[STANDS].life.health; peak = maxf(peak, s->weather.dust); }
        else { if (peak > 0.3f) storm = maxf(storm, grit); else haze = maxf(haze, grit); grit = peak = 0; }
        lungs = maxf(lungs, s->players[STANDS].life.toxicity);
        for (u32 k = 0; k < BODIES; k++) {
            const survival *l = &s->players[k].life;
            low[k] = minf(low[k], l->body_temp); high[k] = maxf(high[k], l->body_temp);
            if (!k) { air_low = minf(air_low, l->air_temp); air_high = maxf(air_high, l->air_temp); }
            if (l->body_temp < BODY_LOW || l->body_temp > BODY_HIGH || l->dead) {
                CHECK(0, "seed %llu, day %d at %.0f h, %s, air %.1f, %s: body %.2f", (unsigned long long)seed, day_index(s->time) + 1, (double)day_fraction(s->time) * 24, weather_names[s->weather.kind], (double)l->air_temp, body_names[k], (double)l->body_temp);
                t = (long)1e12; break;
            }
        }
    }
    float *out = body_out + index * BODY_OUT;
    for (int k = 0; k < BODIES; k++) { out[k * 2] = low[k]; out[k * 2 + 1] = high[k]; }
    out[BODIES * 2] = air_low; out[BODIES * 2 + 1] = air_high; out[BODIES * 2 + 2] = driest;
    out[BODIES * 2 + 3] = storm; out[BODIES * 2 + 4] = haze; out[BODIES * 2 + 5] = lungs;
    sim_destroy(s);
}
static void test_body(void) {
    float low[BODIES], high[BODIES], air_low = 1e9f, air_high = -1e9f, driest = 100, storm = 0, haze = 0, lungs = 0;
    for (int k = 0; k < BODIES; k++) { low[k] = 99; high[k] = 0; }
    body_out = shared_floats(BODY_SEEDS * BODY_OUT);
    in_parallel(body_year, BODY_SEEDS);
    for (int i = 0; i < BODY_SEEDS; i++) {
        const float *out = body_out + i * BODY_OUT;
        for (int k = 0; k < BODIES; k++) { low[k] = minf(low[k], out[k * 2]); high[k] = maxf(high[k], out[k * 2 + 1]); }
        air_low = minf(air_low, out[BODIES * 2]); air_high = maxf(air_high, out[BODIES * 2 + 1]); driest = minf(driest, out[BODIES * 2 + 2]);
        storm = maxf(storm, out[BODIES * 2 + 3]); haze = maxf(haze, out[BODIES * 2 + 4]); lungs = maxf(lungs, out[BODIES * 2 + 5]);
    }
    printf("  a year of the dry basin's weather, seeds 1 to %d: air %.1f to %.1f degrees\n", BODY_SEEDS, (double)air_low, (double)air_high);
    for (int k = 0; k < BODIES; k++) printf("    %-32s body %.2f to %.2f\n", body_names[k], (double)low[k], (double)high[k]);
    /* A margin of a few degrees of air on both sides: the body gives 0.28 degrees per degree below its range, 0.2 above */
    CHECK(air_low > 21.5f && air_high < 32.5f, "air %.1f to %.1f", (double)air_low, (double)air_high);
    for (int k = 0; k < BODIES; k++) CHECK(low[k] > BODY_LOW + 0.3f && high[k] < BODY_HIGH - 0.2f, "%s: body %.2f to %.2f is too little margin", body_names[k], (double)low[k], (double)high[k]);
    CHECK(driest > 50, "thirst: %.0f", (double)driest);
    /* The dust is the one weather of the basin that hurts: never more than somebody caught far from a roof gets over */
    printf("    in the open, bare: the worst dust storm costs %.0f health, the haze of the worst heat wave %.0f; toxins never above %.0f\n", (double)storm, (double)haze, (double)lungs);
    CHECK(storm > 1 && storm < 25 && haze < 3 && lungs < 50, "dust: a storm costs %.0f health, a heat wave %.0f, toxins reach %.0f", (double)storm, (double)haze, (double)lungs);
}

/* --- everything can be got ---
 * The game's content with all taken out that the basin does not have: plants and ores that do not grow in the savanna,
 * animals that do not live there, crates of kinds no place there holds. What validate.c asks of the whole game it is asked
 * of this: every item, recipe, piece and research within reach, without luck at the crates. */
static content dry;
static int dry_problems;
static void dry_report(const char *line) { dry_problems++; CHECK(0, "in the dry basin: %s", line); }
static void test_reach(const world_layout *l) {
    static u8 crate[MAX_LOOT_TABLES];
    memcpy(&dry, &C, sizeof dry);
    dry.node_count = dry.creature_count = 0;
    for (int i = 0; i < C.node_count; i++) if (C.nodes[i].density[BIOME_SAVANNA] > 0) dry.nodes[dry.node_count++] = C.nodes[i];
    /* the trees of its woods are counted where they stand */
    for (int i = l->node_count - l->wood_count - l->cave_nodes; i < l->node_count - l->cave_nodes; i++) {
        const node_def *d = &C.nodes[l->nodes[i].type]; int known = 0;
        for (int k = 0; k < dry.node_count; k++) known |= !strcmp(dry.nodes[k].id, d->id);
        if (!known) dry.nodes[dry.node_count++] = *d;
    }
    for (int i = 0; i < l->loot_count; i++) crate[l->loot[i].table] = 1;
    for (int i = 0; i < C.creature_count; i++) if (C.creatures[i].biomes >> BIOME_SAVANNA & 1) { dry.creatures[dry.creature_count++] = C.creatures[i]; crate[C.creatures[i].loot] = 1; }
    for (int i = 0; i < C.loot_count; i++) if (!crate[i]) dry.loot[i].entry_count = 0;
    int tables = 0;
    for (int i = 0; i < C.loot_count; i++) tables += crate[i];
    printf("  the dry basin has %d of %d plants and ores, %d of %d creatures, %d of %d loot tables\n", dry.node_count, C.node_count, dry.creature_count, C.creature_count, tables, C.loot_count);
    CHECK(content_validate(&C, 0) == 0, "the whole game has problems of its own");
    content_validate(&dry, dry_report);
    /* Why: where the whole game has it from */
    for (int item = 0; item < C.item_count; item++) {
        int got = 0;
        for (int i = 0; i < dry.recipe_count; i++) for (int k = 0; k < dry.recipes[i].output_count; k++) got |= dry.recipes[i].outputs[k].item == item;
        for (int i = 0; i < dry.node_count; i++) { for (int k = 0; k < 4; k++) got |= dry.nodes[i].yield[k].count && dry.nodes[i].yield[k].item == item; for (int k = 0; k < 3; k++) got |= dry.nodes[i].finish[k].count && dry.nodes[i].finish[k].item == item; }
        for (int i = 0; i < dry.loot_count; i++) for (int k = 0; k < dry.loot[i].entry_count; k++) got |= dry.loot[i].entries[k].item == item;
        if (got) continue;
        char why[400] = ""; size_t n = 0;
        for (int i = 0; i < C.node_count; i++) {
            int gives = 0;
            for (int k = 0; k < 4; k++) gives |= C.nodes[i].yield[k].count && C.nodes[i].yield[k].item == item;
            for (int k = 0; k < 3; k++) gives |= C.nodes[i].finish[k].count && C.nodes[i].finish[k].item == item;
            if (gives && n < sizeof why - 80) n += (size_t)snprintf(why + n, sizeof why - n, " %s does not grow there;", C.nodes[i].id);
        }
        for (int i = 0; i < C.loot_count; i++) for (int k = 0; k < C.loot[i].entry_count; k++)
            if (C.loot[i].entries[k].item == item && n < sizeof why - 80) n += (size_t)snprintf(why + n, sizeof why - n, " %s is not found there;", C.loot[i].id);
        CHECK(0, "%s has no source in the dry basin:%s", C.items[item].id, why);
    }
}

/* What stands in a basin: every kind the data promises where the basin has ground for it, and about as much as the old
 * map has. Ground: hectares of the kind's own grounds at its own heights and slopes, times its density */
static void test_land(const terrain *t, const world_layout *l) {
    int count[MAX_NODE_DEFS] = { 0 }, near[MAX_NODE_DEFS] = { 0 }; const int scatter = l->node_count - l->wood_count - l->cave_nodes; float promised = 0;
    static float space[MAX_NODE_DEFS]; float ground_ha[GROUND_COUNT] = { 0 };
    const vec3 home = l->pois[0].pos;
    for (int i = 0; i < l->node_count; i++) { count[l->nodes[i].type]++; near[l->nodes[i].type] += hypotf(l->nodes[i].pos.x - home.x, l->nodes[i].pos.z - home.z) < 200; }
    for (float z = -WORLD_HALF + 4; z < WORLD_HALF; z += 8) for (float x = -WORLD_HALF + 4; x < WORLD_HALF; x += 8) {
        const float h = terrain_height(t, x, z), flat = terrain_normal(t, x, z).y; const ground g = terrain_ground(t, x, z);
        if (h > 0.15f) ground_ha[g] += 64 / 10000.f;
        for (int i = 0; i < C.node_count; i++) {
            const node_def *d = &C.nodes[i];
            if (d->grounds >> g & 1 && flat >= cosf(d->max_slope * (PI_F / 180)) && h <= d->max_height && h >= (d->min_height < 0 ? d->min_height : maxf(d->min_height, 0.15f))) space[i] += 64 / 10000.f * d->density[BIOME_SAVANNA];
        }
    }
    printf("  dry seed %llu, hectares of dry land: sand %.0f, dust %.0f, grass %.0f, rock %.0f, mud %.0f, rubble %.0f\n", (unsigned long long)t->seed,
           (double)ground_ha[GROUND_SAND], (double)ground_ha[GROUND_DUST], (double)ground_ha[GROUND_GRASS], (double)ground_ha[GROUND_ROCK], (double)ground_ha[GROUND_MUD], (double)ground_ha[GROUND_RUBBLE]);
    printf("  %d nodes of the scatter, %d trees of the woods. Per kind, and of those within 200 m of the start:\n   ", scatter, l->wood_count);
    static char notes[2048]; size_t noted = 0;
    for (int i = 0, shown = 0; i < C.node_count; i++) {
        const node_def *d = &C.nodes[i];
        promised += d->density[BIOME_SAVANNA];
        if (!count[i] && d->density[BIOME_SAVANNA] <= 0) continue;
        printf(" %s %d (%d)%s", d->id, count[i], near[i], ++shown % 6 ? "," : "\n   ");
        if (d->density[BIOME_SAVANNA] <= 0 || count[i] >= 3) continue;
        char on[96] = ""; size_t n = 0;
        for (int g = 0; g < GROUND_COUNT; g++) if (d->grounds >> g & 1) n += (size_t)snprintf(on + n, sizeof on - n, " %s", (const char *[]){ "sand", "dust", "grass", "forest", "rock", "snow", "mud", "rubble" }[g]);
        /* The stand-in basin has next to no green or wet ground: said, not failed */
        if (space[i] < 12) { if (noted < sizeof notes - 200) noted += (size_t)snprintf(notes + noted, sizeof notes - noted, "\n    next to no ground for %s in this basin: it grows on%s between %.1f and %.0f m", d->id, on, (double)d->min_height, (double)d->max_height); }
        else CHECK(0, "seed %llu: %d %s in the whole basin, which has room for %.0f. It grows on%s", (unsigned long long)t->seed, count[i], d->id, (double)space[i], on);
    }
    printf("%s\n  the savanna's densities add up to %.1f per hectare\n", notes, (double)promised);
    CHECK(scatter > 20000 && scatter < 45000 && l->node_count < MAX_NODES * 9 / 10, "seed %llu: %d nodes of the scatter, %d in all", (unsigned long long)t->seed, scatter, l->node_count);
}

/* --- four days and nights of a newcomer ---
 * In each season: somebody with nothing on who makes nothing and fights nothing. They stand at the camp day and night, drink
 * what the kit holds and then at the nearest water, eat the kit and then what the land within 300 m gives to bare hands. */
static terrain *basin;                     /* seed BASIN, generated once */
enum { BASIN = 1 };
static sim *dry_world(u64 seed) {
    terrain *t = malloc(sizeof *t);
    if (!t) exit(1);
    if (basin && seed == BASIN) memcpy(t, basin, sizeof *t); else { memset(t, 0, sizeof *t); terrain_generate(t, seed, MAP_DRY, 0); }
    return sim_create_on(&C, seed, t);
}
static driver D;
static void go(sim *s, vec3 to) { s->players[0].body.pos = v3_add(to, v3(0, 0.05f, 0)); s->players[0].body.vel = v3(0, 0, 0); }
static int bag_find(const sim *s, int food) {
    for (int i = 0; i < BAG_SLOTS; i++) {
        const item_stack *st = &s->players[0].bag[i];
        if (stack_empty(st)) continue;
        const item_def *d = &C.items[st->item];
        if (d->kind == ITEM_CONSUMABLE && d->heal >= 0 && d->cure_infection >= 0 && (food ? d->food > 0 && d->start == 0 : d->drink > 0 && d->food <= 0)) return i;
    }
    if (food) for (int i = 0; i < BAG_SLOTS; i++) if (!stack_empty(&s->players[0].bag[i]) && C.items[s->players[0].bag[i].item].food > 0 && C.items[s->players[0].bag[i].item].start) return i;   /* the kit last: it keeps */
    return -1;
}
static int hand_food(const node_def *d) {
    if (!d->pickup && d->min_power) return 0;
    for (int k = 0; k < 4; k++) if (d->yield[k].count && C.items[d->yield[k].item].food > 0) return 1;
    for (int k = 0; k < 3; k++) if (d->finish[k].count && C.items[d->finish[k].item].food > 0) return 1;
    return 0;
}
enum { D_LOW, D_HIGH, D_HEALTH, D_SICK, D_TOXIC, D_KIT_FOOD, D_LAND_FOOD, D_KIT_WATER, D_SIPS, D_FOUND, DAYS_OUT };
static float *days_out;
static void newcomer_days(int k) {
    sim *s = dry_world(BASIN);
    D = (driver){ .r = rng_seed(1) };
    s->cheats.no_ai = 1;                                     /* what lives there has a test of its own */
    s->time = (double)k * SEASON_DAYS * DAY_SECONDS;
    player *const p = &s->players[0]; survival *const l = &p->life;
    const vec3 home = p->body.pos, camp = s->layout->pois[0].pos;
    const char *const name = season_name(MAP_DRY, (season)k);
    if (!k) {
        /* The kit: light, water for more than a day and a bite */
        static long has[MAX_ITEMS]; count_items(s, has);
        CHECK(has[item_of("torch")] == 1 && has[item_of("water_bag")] == 1 && has[item_of("clean_water")] == 4 && has[item_of("jerky")] == 3, "the kit");
        CHECK(!stack_empty(&p->bag[0]) && p->bag[0].item == item_of("torch") && stack_empty(&p->bag[p->hotbar]), "torch in the first place, hands empty");
        float kit = 0; for (int i = 0; i < C.item_count; i++) kit += (float)C.items[i].start * C.items[i].stats.v[STAT_weight];
        CHECK(kit < 5 && content_carry(&C) >= 200, "the kit weighs %.1f kg", (double)kit);
        CHECK(flat_dist_to(home, camp) < CAMP_SAFE, "they arrive %.0f m from the camp's middle", (double)flat_dist_to(home, camp));
    }
    /* the nearest place to stand in fresh water up to the chest */
    vec3 shore = home; float way = 1e9f;
    for (float r = 6; r < 400 && way > 1e8f; r += 2) for (float a = 0; a < 2 * PI_F; a += 2 / r) {
        const float x = camp.x + r * cosf(a), z = camp.z + r * sinf(a), h = terrain_height(s->ground, x, z);
        if (h < -0.8f && h > -1.15f) { way = r; shore = v3(x, h, z); break; }
    }
    CHECK(way < 200, "no water to wade into within 200 m of the camp");
    float low = 99, high = 0, health = 100, sick = 0, toxic = 0;
    int kit_food = 0, land_food = 0, kit_water = 0, sips = 0, found = 0, thirsty = 0, node = -1, away = 0;
    const u64 end = s->tick + (u64)(4 * DAY_SECONDS * SIM_HZ);
    while (s->tick < end && !l->dead) {
        if (s->tick % (2 * SIM_HZ) == 0) {                   /* one thing every two seconds */
            int slot;
            thirsty = l->water < 60 || (thirsty && l->water < 82);
            if (thirsty && (slot = bag_find(s, 0)) >= 0) { order(&D, 0, (sim_cmd){ .kind = CMD_USE_ITEM, .a = (u32)slot, .slots = NO_SLOTS }); kit_water++; }
            else if (thirsty && away != 1) { go(s, shore); away = 1; }
            else if (thirsty) { order(&D, 0, (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS }); sips++; }
            else if (l->food < 65 && (slot = bag_find(s, 1)) >= 0) {
                if (C.items[p->bag[slot].item].start) kit_food++; else land_food++;
                order(&D, 0, (sim_cmd){ .kind = CMD_USE_ITEM, .a = (u32)slot, .slots = NO_SLOTS });
            } else if (l->food < 65) {
                if (node < 0) {
                    float nearest = 300;
                    for (int i = 0; i < s->layout->node_count; i++) {
                        const node_spawn *n = &s->layout->nodes[i]; const float d = flat_dist_to(n->pos, camp);
                        if (d < nearest && !s->nodes[i].gone && n->pos.y > 0.3f && hand_food(&C.nodes[n->type])) { nearest = d; node = i; }
                    }
                    if (node >= 0) { go(s, ground_at(s, s->layout->nodes[node].pos.x + 0.9f, s->layout->nodes[node].pos.z)); away = 2; found++; }
                    else if (away) { go(s, home); away = 0; }
                } else {
                    static const item_stats bare;
                    if (C.nodes[s->layout->nodes[node].type].pickup) node_pick(s, 0, (u32)node); else node_hit(s, 0, (u32)node, &bare, s->layout->nodes[node].pos);
                    if (s->nodes[node].gone) node = -1;
                    /* fibre and feathers stay where they fell */
                    for (int i = 1; i < BAG_SLOTS; i++) if (!stack_empty(&p->bag[i]) && C.items[p->bag[i].item].kind <= ITEM_COMPONENT) p->bag[i] = EMPTY_STACK;
                }
            } else if (away) { go(s, home); away = 0; node = -1; }
        }
        tick(s, &D);
        low = minf(low, l->body_temp); high = maxf(high, l->body_temp); health = minf(health, l->health); sick = maxf(sick, l->infection); toxic = maxf(toxic, l->toxicity);
        if (l->body_temp < 35 || l->body_temp > 39) { CHECK(0, "%s, day %d at %.0f h in %s: the %s does damage, body %.2f, air %.1f", name, day_index(s->time) + 1, (double)day_fraction(s->time) * 24, weather_names[s->weather.kind], l->body_temp < 35 ? "cold" : "heat", (double)l->body_temp, (double)l->air_temp); break; }
    }
    CHECK(!l->dead, "%s: dead on day %d of harm %d, food %.0f, water %.0f, infection %.0f, toxins %.0f", name, day_index(s->time) + 1, p->seep ? p->seep : p->harm, (double)l->food, (double)l->water, (double)l->infection, (double)l->toxicity);
    CHECK(low >= BODY_LOW && high <= BODY_HIGH, "%s: body %.2f to %.2f", name, (double)low, (double)high);
    CHECK(health > 40 && l->food > 25 && l->water > 25, "%s: health down to %.0f, at the end food %.0f and water %.0f", name, (double)health, (double)l->food, (double)l->water);
    float *out = days_out + k * DAYS_OUT;
    out[D_LOW] = low; out[D_HIGH] = high; out[D_HEALTH] = health; out[D_SICK] = sick; out[D_TOXIC] = toxic;
    out[D_KIT_FOOD] = (float)kit_food; out[D_LAND_FOOD] = (float)land_food; out[D_KIT_WATER] = (float)kit_water; out[D_SIPS] = (float)sips; out[D_FOUND] = (float)found;
    sim_destroy(s);
}
static void test_days(void) {
    days_out = shared_floats(SEASON_COUNT * DAYS_OUT);
    in_parallel(newcomer_days, SEASON_COUNT);
    for (int k = 0; k < SEASON_COUNT; k++) {
        const float *o = days_out + k * DAYS_OUT;
        printf("  four days of a newcomer in the %-6s: body %.2f to %.2f, health at least %.0f, infection up to %.0f, toxins up to %.0f; ate %.0f of the kit and %.0f of the land from %.0f plants and nests, drank %.0f of the kit and %.0f times at the water\n",
               season_name(MAP_DRY, (season)k), (double)o[D_LOW], (double)o[D_HIGH], (double)o[D_HEALTH], (double)o[D_SICK], (double)o[D_TOXIC], (double)o[D_KIT_FOOD], (double)o[D_LAND_FOOD], (double)o[D_FOUND], (double)o[D_KIT_WATER], (double)o[D_SIPS]);
    }
}

/* --- what lives there ---
 * The first three days of a new world, AI on: by day somebody walks about within 250 m of the start, by night they stay at
 * the camp. Nothing that hunts shows itself within 300 m, nothing attacks at night, and there is game to be seen. */
enum { QUIET = 3, LATE = 2 };
static int hunts(const creature_def *d) { return d->mind == MIND_PREDATOR || d->mind == MIND_HUMAN || d->mind == MIND_DRONE; }
static void quiet_days(int index) {
    const u64 seed = (u64)index + 1; const unsigned long long id = seed;
    sim *s = dry_world(seed);
    D = (driver){ .r = rng_seed(seed) };
    rng r = rng_seed(seed * 77);
    player *const p = &s->players[0]; survival *const l = &p->life;
    const vec3 home = p->body.pos, camp = s->layout->pois[0].pos;
    u32 told_of = 0; int game = 0, game_most = 0, blows = 0;
    const u64 end = s->tick + (u64)(3 * DAY_SECONDS * SIM_HZ);
    while (s->tick < end && !l->dead) {
        const float hour = day_fraction(s->time); const int night = hour > 0.72f || hour < 0.27f;
        /* Like anybody they keep their distance from boars, and go home when one comes close */
        float nearest = 1e9f;
        if (s->tick % SIM_HZ == 0) for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].mode != CM_DEAD) nearest = minf(nearest, flat_dist_to(s->creatures[i].body.pos, p->body.pos));
        if (s->tick % (20 * SIM_HZ) == 0 || nearest < 20) {
            const float a = rng_range(&r, 0, 2 * PI_F), d = rng_range(&r, 0, 250), x = camp.x + d * cosf(a), z = camp.z + d * sinf(a);
            float clear = 1e9f;
            for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].mode != CM_DEAD) clear = minf(clear, hypotf(s->creatures[i].body.pos.x - x, s->creatures[i].body.pos.z - z));
            if (night || nearest < 20) go(s, home);
            else if (clear > 45 && terrain_height(s->ground, x, z) > 1 && terrain_normal(s->ground, x, z).y > 0.85f) go(s, ground_at(s, x, z));
        }
        l->food = l->water = 90;
        const float before = l->health;
        tick(s, &D);
        if (l->health < before - 0.5f && p->harm == HARM_CREATURE) {
            blows++;
            CHECK(!night, "seed %llu: attacked at the camp in the night of day %d", id, day_index(s->time) + 1);
        }
        if (s->tick % SIM_HZ) continue;
        game = 0;
        for (int i = 0; i < s->creature_top; i++) {
            const creature *c = &s->creatures[i];
            if (!c->used || c->mode == CM_DEAD) continue;
            const creature_def *d = &C.creatures[c->def]; const float off = flat_dist_to(c->body.pos, camp);
            game += !hunts(d) && off < 300;
            if (hunts(d) && off < 300 && !(told_of >> c->def & 1)) { told_of |= 1u << c->def; CHECK(0, "seed %llu, day %d at %.0f h: a %s %.0f m from the start", id, day_index(s->time) + 1, (double)hour * 24, d->id, (double)off); }
        }
        game_most = maxi(game_most, game);
    }
    CHECK(!l->dead, "seed %llu: dead on day %d", id, day_index(s->time) + 1);
    CHECK(game_most >= 2, "seed %llu: no game near the start", id);
    printf("  dry seed %llu, day 1 to 3: up to %d deer and boar within 300 m of the start, %d blows taken%s\n", id, game_most, blows, told_of ? "" : ", no hunter seen");
    sim_destroy(s);
}

/* Later the land is not empty of danger. From day ten somebody who cannot be hurt walks the whole basin for two days and
 * nights, a minute at each stop: every other stop lies a hundred metres from one of the world's places, with their back
 * to it (nothing appears where somebody looks), the rest anywhere dry. The places are held, hunters roam between them,
 * what does not live in the savanna is not there, and what lives far out keeps far from the start. */
static void late_days(int index) {
    const u64 seed = (u64)index + 1; const unsigned long long id = seed;
    sim *s = dry_world(seed);
    D = (driver){ .r = rng_seed(seed) };
    rng r = rng_seed(seed * 91);
    player *const p = &s->players[0];
    const world_layout *const l = s->layout; const vec3 camp = l->pois[0].pos;
    static u8 met[65536 / 8], before[65536 / 8];   /* groups of hunters about now and a second ago: their numbers are used again */
    u32 told_of = 0, kinds = 0, far_kinds = 0; int stops = 0, place = 0, held_now = 0, visited = 0, held = 0, guards = 0, roaming = 0;
    s->time += 9 * DAY_SECONDS;
    p->cheats.god = 1;
    const u64 end = s->tick + (u64)(2 * DAY_SECONDS * SIM_HZ);
    while (s->tick < end) {
        if (s->tick % (60 * SIM_HZ) == 0) {
            visited += place > 0; held += held_now;
            place = stops % 2 && l->poi_count > 1 ? 1 + stops / 2 % (l->poi_count - 1) : 0; held_now = 0; stops++;
            for (int k = 0; k < 200; k++) {
                const float a = rng_range(&r, 0, 2 * PI_F), d = rng_range(&r, 100, 130);
                const float x = place ? l->pois[place].pos.x + d * cosf(a) : rng_range(&r, -WORLD_HALF + 150, WORLD_HALF - 150), z = place ? l->pois[place].pos.z + d * sinf(a) : rng_range(&r, -WORLD_HALF + 150, WORLD_HALF - 150);
                if (terrain_height(s->ground, x, z) < 1 || terrain_normal(s->ground, x, z).y < 0.85f || hypotf(x - camp.x, z - camp.z) < 150) continue;
                go(s, ground_at(s, x, z));
                if (place) D.in[0].yaw = atan2f(l->pois[place].pos.x - x, l->pois[place].pos.z - z);
                break;
            }
        }
        tick(s, &D);
        if (s->tick % SIM_HZ) continue;
        memcpy(before, met, sizeof before); memset(met, 0, sizeof met);
        for (int i = 0; i < s->creature_top; i++) {
            const creature *c = &s->creatures[i];
            if (!c->used || c->mode == CM_DEAD) continue;
            const creature_def *d = &C.creatures[c->def]; const float off = flat_dist_to(c->body.pos, camp);
            if ((!(d->biomes >> BIOME_SAVANNA & 1) || (d->savanna[1] >= 100 && off < 700)) && !(told_of >> c->def & 1)) {
                told_of |= 1u << c->def;
                CHECK(0, "seed %llu, day %d: a %s %.0f m from the start", id, day_index(s->time) + 1, d->id, (double)off);
            }
            if (!hunts(d)) continue;
            int holds = 0;                             /* the place it holds, as spawn_at_pois has it, with the spread of its group */
            for (int k = 1; k < l->poi_count && !holds; k++) if (d->mind != MIND_PREDATOR && flat_dist_to(c->home, l->pois[k].pos) < l->pois[k].radius + 25) holds = k;
            held_now |= place && holds == place;
            const int known = (met[c->group >> 3] | before[c->group >> 3]) >> (c->group & 7) & 1;
            met[c->group >> 3] |= (u8)(1 << (c->group & 7));
            if (known) continue;
            if (holds) guards++; else { roaming++; kinds |= 1u << c->def; }
            if (off > 700) far_kinds |= 1u << c->def;
        }
    }
    char names[160] = "", far_names[160] = ""; size_t n = 0, m = 0;
    for (int i = 0; i < C.creature_count; i++) {
        if (kinds >> i & 1) n += (size_t)snprintf(names + n, sizeof names - n, " %s", C.creatures[i].id);
        if (far_kinds >> i & 1 && C.creatures[i].savanna[1] >= 100) m += (size_t)snprintf(far_names + m, sizeof far_names - m, " %s", C.creatures[i].id);
    }
    printf("  dry seed %llu, day 10 and 11, %d stops all over the basin: %d of %d places visited are held, %d groups of guards, %d groups of hunters roaming:%s; far out also:%s\n", id, stops, held, visited, guards, roaming, names, m ? far_names : " nothing more");
    CHECK(visited >= 10 && held * 2 >= visited, "seed %llu: on day ten only %d of %d places are held", id, held, visited);
    CHECK(roaming >= 2, "seed %llu: on day ten nothing hunts between the places (%d groups in two days)", id, roaming);
    sim_destroy(s);
}
static void foes_case(int index) { if (index < QUIET) quiet_days(index); else late_days(index - QUIET); }

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    if (wanted("weather")) test_weather();
    if (wanted("body")) test_body();
    if (wanted("land") || wanted("reach") || wanted("days")) {
        world_layout *l = calloc(1, sizeof *l);
        basin = calloc(1, sizeof *basin);
        if (!l || !basin) return 1;
        terrain_generate(basin, BASIN, MAP_DRY, 0); world_populate(l, basin, &C);
        if (wanted("land")) test_land(basin, l);
        if (wanted("reach")) test_reach(l);
        free(l);
    }
    if (wanted("days")) test_days();
    if (wanted("foes")) in_parallel(foes_case, QUIET + LATE);
    free(basin);
    if (g_fails) { printf("dry_life: %d failures\n", g_fails); return 1; }
    puts("dry_life: ok");
    return 0;
}
