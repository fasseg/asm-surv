/* What a tick costs on a full server, and in the worst moments such a server can have. A plain build: make bench-sim,
 * one scene alone: build/plain/bench_sim town. The town is the goal: 128 players, 30,000 pieces and 500 creatures,
 * a tick below GOAL_MEAN ms on average and never above GOAL_WORST. The other scenes have to stay below GOAL_WORST. */
#include "online_fixture.h"
#include <sys/stat.h>

enum { TOWN_PIECES = 30000, TOWN_CREATURES = 500, BIG = 30, BIG_STOREYS = 7, BIG_POWERED = 2000 };
#define GOAL_MEAN 6.0
#define GOAL_WORST 14.0
#define SAVE "build/tests/bench_town.sav"

/* --- measuring --- */

static const char *const part_names[PART_COUNT] = { "orders", "players", "survival", "craft", "network", "build", "rooms", "nodes", "creatures", "combat", "items", "stamps" };
typedef struct meter { int n, cap; double sum, worst; u64 part[PART_COUNT], worst_part[PART_COUNT], most[PART_COUNT]; u64 worst_tick; float *each; } meter;
static u64 lap[PART_COUNT];
static int missed;

static double wall_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }

static void timed(sim *s, driver *d, meter *m) {
    memset(lap, 0, sizeof lap);
    sim_lap = lap;
    const double t0 = now_ms();
    tick(s, d);
    const double ms = now_ms() - t0;
    sim_lap = 0;
    if (m->n == m->cap) { m->cap = m->cap ? m->cap * 2 : 4096; m->each = realloc(m->each, sizeof(float) * (size_t)m->cap); }
    m->each[m->n++] = (float)ms;
    m->sum += ms;
    for (int k = 0; k < PART_COUNT; k++) { m->part[k] += lap[k]; if (lap[k] > m->most[k]) m->most[k] = lap[k]; }
    if (ms > m->worst) { m->worst = ms; m->worst_tick = s->tick - 1; memcpy(m->worst_part, lap, sizeof lap); }
}

static int by_time(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static void biggest(const u64 *part, double scale, char *out, size_t size) {
    int order[PART_COUNT];
    for (int k = 0; k < PART_COUNT; k++) { int j = k; for (; j && part[order[j - 1]] < part[k]; j--) order[j] = order[j - 1]; order[j] = k; }
    size_t at = 0;
    for (int k = 0; k < 3 && at < size; k++) at += (size_t)snprintf(out + at, size - at, "%s%s %.2f", k ? ", " : "", part_names[order[k]], (double)part[order[k]] * scale);
}
/* goal: 2 the town's (mean and worst), 1 worst only, 0 none */
static void report(const char *name, meter *m, int goal) {
    if (!m->n) return;
    qsort(m->each, (size_t)m->n, sizeof(float), by_time);
    const double mean = m->sum / m->n, p99 = (double)m->each[(int)((double)(m->n - 1) * 0.99)];
    char in_mean[128], in_worst[128];
    biggest(m->part, 1e-6 / m->n, in_mean, sizeof in_mean);
    biggest(m->worst_part, 1e-6, in_worst, sizeof in_worst);
    const int bad = (goal == 2 && mean > GOAL_MEAN) || (goal && m->worst > GOAL_WORST);
    printf("%-28s %6d ticks  mean %6.3f  p99 %6.3f  worst %7.3f ms%s\n", name, m->n, mean, p99, m->worst, bad ? "   ABOVE THE GOAL" : "");
    printf("%-28s   mean: %s   worst tick %llu: %s\n", "", in_mean, (unsigned long long)m->worst_tick, in_worst);
    missed += bad;
    free(m->each);
    *m = (meter){ 0 };
}

/* --- building --- */

typedef struct site { vec3 at; float half; } site;
typedef struct tally { char why[48]; int n; } tally;
static tally fails[24];
static int placed;

/* Level ground for the towns to stand on: dry, not in anybody's ruins. Biggest first, the list is sorted by nothing else. */
static float site_slope = 10;                    /* how much the ground of a site may rise before it is levelled */
static int find_sites(const sim *s, site *out, int max, float half, float step, const site *taken, int taken_n) {
    int n = 0;
    for (float z = -1850; z < 1850 && n < max; z += step) for (float x = -1850; x < 1850 && n < max; x += step) {
        float lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < 25; k++) {
            const float h = terrain_height(s->ground, x + (float)(k % 5 - 2) * half * 0.5f, z + (float)(k / 5 - 2) * half * 0.5f);
            lo = minf(lo, h); hi = maxf(hi, h);
        }
        int ok = lo > SEA_LEVEL + 3 && hi - lo < site_slope && hi < 300;
        for (int k = 0; k < s->layout->poi_count && ok; k++) ok = hypotf(s->layout->pois[k].pos.x - x, s->layout->pois[k].pos.z - z) > s->layout->pois[k].radius + half + 40;
        for (int k = 0; k < taken_n && ok; k++) ok = maxf(fabsf(taken[k].at.x - x), fabsf(taken[k].at.z - z)) > taken[k].half + half + 45;
        for (int k = 0; k < s->layout->prop_count && ok; k++) ok = maxf(fabsf(s->layout->props[k].pos.x - x), fabsf(s->layout->props[k].pos.z - z)) > half + 14;
        if (ok) out[n++] = (site){ v3(x, terrain_height(s->ground, x, z), z), half };
    }
    return n;
}

static void flatten(terrain *t, const site *at) {
    const float reach = at->half + 12;
    for (int z = (int)((at->at.z - reach + WORLD_HALF) / TERRAIN_STEP); z <= (int)((at->at.z + reach + WORLD_HALF) / TERRAIN_STEP) + 1; z++)
        for (int x = (int)((at->at.x - reach + WORLD_HALF) / TERRAIN_STEP); x <= (int)((at->at.x + reach + WORLD_HALF) / TERRAIN_STEP) + 1; x++) {
            if (x < 0 || z < 0 || x >= TERRAIN_N || z >= TERRAIN_N) continue;
            const float dx = fabsf((float)x * TERRAIN_STEP - WORLD_HALF - at->at.x), dz = fabsf((float)z * TERRAIN_STEP - WORLD_HALF - at->at.z);
            const float w = clampf((maxf(dx, dz) - at->half - 4) / 8, 0, 1);
            float *h = &t->height[z * TERRAIN_N + x];
            *h = at->at.y + (*h - at->at.y) * w;
        }
}

/* No tree and no rock where the town goes */
static void clear_site(sim *s, const site *at) {
    for (int i = 0; i < s->layout->node_count; i++) {
        const vec3 p = s->layout->nodes[i].pos;
        if (maxf(fabsf(p.x - at->at.x), fabsf(p.z - at->at.z)) > at->half + 5) continue;
        if (s->nodes[i].body != PHYS_NONE) phys_remove(s->phys, s->nodes[i].body);
        s->nodes[i] = (node_state){ .hp = 0, .respawn = 1e9f, .body = PHYS_NONE, .gone = 1 };
    }
}

static u32 put(sim *s, u32 who, const char *id, vec3 pos, float yaw) {
    s->players[who].body.pos = v3_add(pos, v3(0.4f, 0, 0.4f));
    s->event_count = 0;
    build_command(s, who, &(sim_cmd){ .kind = CMD_BUILD, .who = (u8)who, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .yaw = yaw, .slots = NO_SLOTS });     /* scenery: no claims, no limits */
    for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_PIECE_PLACED) { placed++; return s->events[i].index; }
    char why[48];
    snprintf(why, sizeof why, "%.12s: %.30s", id, told(s, who));
    size_t k = 0;
    while (k + 1 < COUNT(fails) && fails[k].n && strcmp(fails[k].why, why)) k++;
    snprintf(fails[k].why, sizeof fails[k].why, "%s", why);
    fails[k].n++;
    return NONE32;
}

static void link_up(sim *s, u32 who, u32 a, u32 b, link_kind kind) {
    if (a == NONE32 || b == NONE32) return;
    network_command(s, who, &(sim_cmd){ .kind = CMD_LINK, .who = (u8)who, .a = s->pieces[a].device, .b = s->pieces[b].device, .n = (u32)kind });
}
static void fill(sim *s, u32 at, const char *item, int count) {
    if (at == NONE32 || s->pieces[at].device == NONE16 || s->devices[s->pieces[at].device].container == NONE16) return;
    item_stack st = stack_make(&C, item_of(item), count, 50);
    container *c = &s->containers[s->devices[s->pieces[at].device].container];
    slots_add(&C, c->slot, c->slots, &st);
}

/* What stands in a house, in the order it is put down: the cells are walked storey by storey. Devices of one line are
 * wired to each other as they come. */
typedef struct thing { const char *id; char line; } thing;         /* line: p power, w water, - none */
static const thing home[] = {
    { "generator", 'p' }, { "battery", 'p' }, { "switch_box", 'p' }, { "lamp_wall", 'p' }, { "heater", 'p' }, { "refrigerator", 'p' }, { "arc_furnace", 'p' }, { "air_filter", 'p' },
    { "chest_wood", '-' }, { "workbench", '-' }, { "bed", '-' }, { "water_tank", 'w' }, { "purifier", 'w' }, { "forge", '-' }, { "crate_metal", '-' }, { "table", '-' },
    { "electronics_bench", 'p' }, { "flood_light", 'p' }, { "locker", '-' }, { "research_table", '-' }, { "cooler", 'p' }, { "turret_laser", 'p' }, { "chair", '-' }, { "kiln", '-' },
    { "alarm", 'p' }, { "shelf", '-' }, { "fabricator", 'p' }, { "battery_large", 'p' }, { "machine_shop", 'p' }, { "loom", '-' }, { "shield_generator", 'p' }, { "tannery_rack", '-' },
};
static const thing hut[] = { { "bed_roll", '-' }, { "chest_wood", '-' }, { "workbench", '-' }, { "lamp_oil", '-' } };
/* The big house: generators, one switch, and behind it everything else on one line */
static thing plant[BIG_POWERED];
static void plan_plant(void) {
    static const char *const machines[] = { "lamp_wall", "heater", "flood_light", "air_filter", "lamp_wall", "cooler", "battery", "lamp_wall" };
    for (int i = 0; i < BIG_POWERED; i++) plant[i] = (thing){ i < 24 ? "generator" : i == 24 ? "switch_box" : machines[i % COUNT(machines)], 'p' };
}

/* A house of n x n cells and so many storeys, corner at `o`. Every `spacing`-th cell inside gets a thing from the list,
 * at most `most` of them. Stops when the world has `limit` pieces. Returns the switch of its power line. */
static u32 house(sim *s, u32 who, vec3 o, int n, int storeys, const char *tier, const thing *list, int list_n, int most, int spacing, int limit) {
    char id[40];
    #define ID(shape) (snprintf(id, sizeof id, "%s_%s", shape, tier), id)
    #define MORE (placed < limit)
    u32 last_w = NONE32, power_switch = NONE32;
    static u32 line[BIG_POWERED + 64];                       /* what is on the power line; from the switch on, behind it */
    int put_things = 0, line_n = 0, behind = 0;
    for (int z = 0; z < n && MORE; z++) for (int x = 0; x < n && MORE; x++) put(s, who, ID("foundation"), v3(o.x + 3 * (float)x, o.y, o.z + 3 * (float)z), 0);
    for (int f = 0; f < storeys && MORE; f++) {
        const float y = o.y + 3 * (float)f, far = 3 * (float)(n - 1) + 1.5f;
        for (int k = 0; k < n && MORE; k++) {
            const float along = 3 * (float)k;
            const int door = f == 0 && k == n / 2;
            const u32 front = put(s, who, ID(door ? "doorway" : k % 3 == 1 ? "window" : "wall"), v3(o.x + along, y, o.z - 1.5f), 0);
            if (door && front != NONE32) put(s, who, ID("door"), v3(o.x + along, y, o.z - 1.5f), 0);
            put(s, who, ID("wall"), v3(o.x + along, y, o.z + far), 0);
            put(s, who, ID("wall"), v3(o.x - 1.5f, y, o.z + along), PI_F * 0.5f);
            put(s, who, ID(k % 4 == 2 ? "window" : "wall"), v3(o.x + far, y, o.z + along), PI_F * 0.5f);
        }
        for (int z = 0; z < n - 1 && MORE; z += 2) for (int x = 0; x < n - 1 && MORE; x += 2) put(s, who, ID("pillar"), v3(o.x + 3 * (float)x + 1.5f, y, o.z + 3 * (float)z + 1.5f), 0);
        for (int z = 1; z < n - 1 && MORE; z++) for (int x = 1; x < n - 1 && MORE; x++) {
            if ((x + z * 3) % spacing || put_things >= most || (f == 0 && x == n / 2)) continue;     /* the way in stays free */
            const thing *t = &list[put_things % list_n];
            const u32 i = put(s, who, t->id, v3(o.x + 3 * (float)x, y, o.z + 3 * (float)z), (float)(put_things % 4) * PI_F * 0.5f);
            put_things++;
            if (i == NONE32) continue;
            if (t->line == 'p' && line_n < (int)COUNT(line)) {
                /* A cable reaches 25 m: to the nearest one on the line, which after the switch is one behind it */
                u32 to = NONE32;
                for (int k = line_n - 1; k >= behind && k >= line_n - 600; k--)
                    if (to == NONE32 || v3_dist(s->pieces[line[k]].pos, s->pieces[i].pos) < v3_dist(s->pieces[to].pos, s->pieces[i].pos)) to = line[k];
                s->event_count = 0;
                link_up(s, who, to, i, LINK_POWER);
                int linked = to == NONE32;
                for (int k = 0; k < s->event_count; k++) linked |= s->events[k].kind == EV_LINKED;
                if (!linked) continue;                       /* not something for a cable, or nothing in reach */
                if (!strcmp(t->id, "switch_box") && power_switch == NONE32) behind = line_n;
                line[line_n++] = i;
            }
            if (t->line == 'w') { link_up(s, who, last_w, i, LINK_WATER); last_w = i; }
            if (!strcmp(t->id, "switch_box") && power_switch == NONE32) power_switch = i;
            if (!strcmp(t->id, "generator") || !strcmp(t->id, "forge") || !strcmp(t->id, "kiln")) fill(s, i, "log", 60);
            if (!strcmp(t->id, "chest_wood") || !strcmp(t->id, "crate_metal") || !strcmp(t->id, "locker")) { fill(s, i, "plank", 40); fill(s, i, "raw_meat", 5); fill(s, i, "rifle_round", 60); }
        }
        for (int z = 0; z < n && MORE; z++) for (int x = 0; x < n && MORE; x++) put(s, who, ID("floor"), v3(o.x + 3 * (float)x, y + 3, o.z + 3 * (float)z), 0);
    }
    #undef ID
    #undef MORE
    return power_switch;
}

typedef struct town { sim *s; site sites[160]; int site_n, big; u32 big_switch; vec3 home[MAX_PLAYERS]; } town;
static int big_cells = BIG, big_storeys = BIG_STOREYS, big_only;      /* the giant scene makes the big house the only one */

/* The big house first: one base of more than 10,000 pieces with 2,000 machines on one power line. Then halls and huts
 * until the world holds `pieces`. Everybody gets a place to stand at one of them. */
static void build_town(town *t, int pieces, int players) {
    sim *first = world_real();
    site big[4], mid[60], small[160];
    plan_plant();
    const int big_n = find_sites(first, big, COUNT(big), 3.0f * (float)big_cells * 0.5f + 6, big_only ? 97 : 310, 0, 0);
    int taken = mini(big_n, 1);
    memcpy(t->sites, big, sizeof(site) * (size_t)taken);
    const int mid_n = find_sites(first, mid, COUNT(mid), 24, 205, t->sites, taken);
    for (int i = 0; i < mid_n && taken < 45; i++) t->sites[taken++] = mid[i];
    const int small_n = find_sites(first, small, COUNT(small), 12, 133, t->sites, taken);
    for (int i = 0; i < small_n && taken < (int)COUNT(t->sites); i++) t->sites[taken++] = small[i];
    if (big_only) taken = mini(big_n, 1);
    t->site_n = taken; t->big = big_n > 0;
    terrain *land = malloc(sizeof *land);
    memcpy(land, first->ground, sizeof *land);
    sim_destroy(first);
    for (int i = 0; i < taken; i++) flatten(land, &t->sites[i]);
    sim *s = t->s = sim_create_on(&C, REAL_SEED, land);
    crowd(s, players);
    for (int w = 0; w < players; w++) { kit(s, (u32)w, 3); s->players[w].cheats.noclip = s->players[w].cheats.build_free = 1; }
    for (int i = 0; i < taken; i++) { t->sites[i].at.y = terrain_height(s->ground, t->sites[i].at.x, t->sites[i].at.z); clear_site(s, &t->sites[i]); }

    /* Several people own a part of the larger places; the huts are one person's */
    placed = 0;
    int built_sites = 0;
    for (int i = 0; i < taken && placed < pieces; i++, built_sites++) {
        const site *at = &t->sites[i];
        const int is_big = t->big && i == 0, is_hut = at->half < 20, more = pieces > 2 * TOWN_PIECES;        /* to fill the world, the halls are towers */
        const int n = is_big ? big_cells : is_hut ? 3 + i % 2 : more ? 13 + i % 3 : 7 + i % 3, storeys = is_big ? big_storeys : is_hut ? 1 + i % 2 : more ? 5 : 2;
        const vec3 o = v3(at->at.x - 1.5f * (float)(n - 1), at->at.y + 0.1f, at->at.z - 1.5f * (float)(n - 1));
        const u32 who = (u32)(i % players);
        const u32 sw = house(s, who, o, n, storeys, is_big ? "composite" : i % 3 ? "wood" : "concrete", is_big ? plant : is_hut ? hut : home, is_big ? COUNT(plant) : is_hut ? COUNT(hut) : COUNT(home),
                             is_big ? BIG_POWERED : n * n * storeys / (more ? 1 : 4), is_big ? 2 : is_hut || more ? 1 : 3, pieces);
        if (is_big) t->big_switch = sw;
    }
    /* Home: by the door of a house, a few in each */
    for (int w = 0; w < players; w++) {
        const site *at = &t->sites[w % maxi(built_sites, 1)];
        t->home[w] = ground_at(s, at->at.x + (float)(w / maxi(built_sites, 1) % 5 - 2) * 1.4f, at->at.z - at->half - 3 - (float)(w / maxi(built_sites, 1) / 5) * 1.4f);
        s->players[w].body.pos = t->home[w];
        s->players[w].body.vel = v3(0, 0, 0);
        s->players[w].cheats.noclip = s->players[w].cheats.build_free = 0;
    }
    s->event_count = 0;
    printf("town: %d pieces, %d devices, %d links, %d containers, %d houses on %d sites, %d players\n", placed, s->device_top, s->link_top, s->container_top - s->layout->loot_count, built_sites, taken, players);
    for (size_t k = 0; k < COUNT(fails) && fails[k].n; k++) printf("  not built %d x %s\n", fails[k].n, fails[k].why);
    memset(fails, 0, sizeof fails);
}

/* Wildlife and worse around the people, as a world has after a while */
static void wildlife(town *t, int count) {
    sim *s = t->s;
    static const char *const kinds[] = { "wolf", "boar", "deer", "bear", "crawler", "mutant", "scavenger", "scavenger_heavy", "drone_scout", "deer", "boar", "wolf" };
    rng r = rng_seed(99);
    int made = 0;
    for (int k = 0; k < count * 20 && made < count; k++) {
        const vec3 at = t->home[rng_below(&r, (u32)s->player_top)];
        const float a = rng_range(&r, 0, 2 * PI_F), d = rng_range(&r, 25, 150);
        const vec3 p = ground_at(s, at.x + d * cosf(a), at.z + d * sinf(a));
        if (p.y < SEA_LEVEL + 1 || fabsf(p.x) > WORLD_HALF - 40 || fabsf(p.z) > WORLD_HALF - 40) continue;
        made += creature_spawn(s, creature_of(kinds[k % COUNT(kinds)]), p, 0) >= 0;
    }
}

static int live(const sim *s) { int n = 0; for (int i = 0; i < s->creature_top; i++) n += s->creatures[i].used && s->creatures[i].mode != CM_DEAD; return n; }
static int pieces_of(const sim *s) { int n = 0; for (int i = 0; i < s->piece_top; i++) n += s->pieces[i].used; return n; }
static void state(const sim *s) {
    int drops = 0, here = 0;
    for (int i = 0; i < s->drop_top; i++) drops += s->drops[i].used;
    for (int i = 0; i < s->player_top; i++) here += player_active(s, (u32)i);
    printf("  now: %d players, %d pieces, %d creatures alive, %d drops, %d rooms\n", here, pieces_of(s), live(s), drops, s->room_count);
}

/* --- the scenes --- */

static terrain *town_ground;
static town T;

/* The town as saved, in a world of its own */
static sim *town_copy(double *load_ms) {
    terrain *g = malloc(sizeof *g);
    memcpy(g, town_ground, sizeof *g);
    sim *s = sim_create_on(&C, REAL_SEED, g);
    char error[128] = "";
    const double t0 = wall_ms();
    if (sim_load(s, SAVE, error, sizeof error)) { printf("can't load the town: %s\n", error); exit(1); }
    if (load_ms) *load_ms = wall_ms() - t0;
    sim_stamps_on(s);                            /* as a server has them */
    return s;
}

static void walkers(driver *d, u32 every) { *d = (driver){ .r = rng_seed(7), .kinds = ALL_KINDS & ~KIND(CMD_SLEEP), .every = every }; }

/* Everybody at home, about an order a second from each: looking into chests, building a little, crafting */
static void scene_town(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    for (int i = 0; i < 300; i++) { drive(&d, s); tick(s, &d); }            /* what loading left to do is another scene */
    for (int i = 0; i < 3600; i++) { drive(&d, s); timed(s, &d, &m); }
    report("town, a minute", &m, 2);
    state(s);
    sim_destroy(s);
}

/* The same with everybody pressing buttons as fast as the server takes them: a build, a removal, a door every tick */
static void scene_busy(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 5);
    meter m = { 0 };
    for (int i = 0; i < 300; i++) { drive(&d, s); tick(s, &d); }
    for (int i = 0; i < 2400; i++) { drive(&d, s); timed(s, &d, &m); }
    report("town, everybody busy", &m, 1);
    state(s);
    sim_destroy(s);
}

/* All 128 in one spot with guns and blades, allowed to hurt each other, and a horde around them */
static void scene_fight(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 20);
    s->rules.pvp = 1;
    const site *at = &T.sites[T.site_n > 3 ? 3 : 0];
    const vec3 centre = ground_at(s, at->at.x, at->at.z - at->half - 22);
    for (int w = 0; w < s->player_top; w++) {
        put_player(s, (u32)w, centre.x + (float)(w % 12) * 1.1f - 6, centre.z + (float)(w / 12) * 1.1f - 6);
        item_stack weapon = stack_make(&C, item_of(w % 3 == 0 ? "rifle_auto" : w % 3 == 1 ? "sword" : "bow"), 1, 60);
        weapon.charge = w % 3 == 0 ? 30 : w % 3 == 2 ? 1 : 0;
        s->players[w].bag[0] = weapon;
        s->players[w].hotbar = 0;
        player_give(s, (u32)w, stack_make(&C, item_of(w % 3 == 2 ? "arrow" : "rifle_round"), 90, 50));
    }
    static const char *const horde[] = { "wolf", "mutant", "scavenger", "crawler", "scavenger_heavy", "bear", "drone_assault" };
    rng r = rng_seed(5);
    for (int k = 0, made = 0; k < 2000 && made < 220; k++) {
        const float a = rng_range(&r, 0, 2 * PI_F), dist = rng_range(&r, 14, 45);
        made += creature_spawn(s, creature_of(horde[k % COUNT(horde)]), ground_at(s, centre.x + dist * cosf(a), centre.z + dist * sinf(a)), 0) >= 0;
    }
    meter m = { 0 };
    int killed = 0, hits = 0, deaths = 0;
    for (int i = 0; i < 1800; i++) {
        drive(&d, s);
        /* The horde does not run out */
        if (i % 60 == 0) for (int k = 0, made = 0; k < 400 && made < 30 && live(s) < 260; k++) {
            const float a = rng_range(&r, 0, 2 * PI_F), dist = rng_range(&r, 14, 45);
            made += creature_spawn(s, creature_of(horde[k % COUNT(horde)]), ground_at(s, centre.x + dist * cosf(a), centre.z + dist * sinf(a)), 0) >= 0;
        }
        for (int w = 0; w < s->player_top; w++) { d.in[w].attack = (i + w) % 40 < 30; d.in[w].move_z = (i / 120 + w) % 2 ? 1.0f : -1.0f; }
        if (i % 20 == 0) for (int w = 0; w < s->player_top; w++) if (d.n < (int)COUNT(d.cmd)) order(&d, (u32)w, (sim_cmd){ .kind = s->players[w].life.dead ? CMD_RESPAWN : CMD_RELOAD, .slots = NO_SLOTS });
        timed(s, &d, &m);
        for (int k = 0; k < s->event_count; k++) killed += s->events[k].kind == EV_CREATURE_DIED;
        /* Nobody gets out of it by dying */
        for (int w = 0; w < s->player_top; w++) if (!s->players[w].life.dead) { s->players[w].life.health = 100; s->players[w].life.food = s->players[w].life.water = 80; } else deaths++;
        for (int k = 0; k < s->event_count; k++) hits += s->events[k].kind == EV_HIT_CREATURE;
    }
    printf("  %d hits, %d creatures killed, %d alive at the end, players down for %d ticks in all\n", hits, killed, live(s), deaths);
    report("128 fighting in one spot", &m, 1);
    state(s);
    sim_destroy(s);
}

static int big_base(const sim *s) { return T.big ? (int)base_at(s, T.sites[0].at) : -1; }

/* The big house loses every foundation in one tick, as under a bomb nobody has */
static void scene_collapse(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    for (int i = 0; i < 120; i++) { drive(&d, s); tick(s, &d); }
    const int b = big_base(s), before = pieces_of(s);
    int cut = 0;
    for (int i = 0; i < s->piece_top; i++)
        if (s->pieces[i].used && s->pieces[i].base == b && C.pieces[s->pieces[i].def].shape == SHAPE_FOUNDATION) { piece_destroy(s, (u32)i, NOBODY); cut++; }
    int ticks = 0;
    for (; ticks < 3600 && (ticks < 60 || s->structure_dirty); ticks++) { drive(&d, s); timed(s, &d, &m); }
    for (int i = 0; i < 600; i++) { drive(&d, s); timed(s, &d, &m); }
    printf("  %d foundations cut, %d of %d pieces fell within %d ticks\n", cut, before - pieces_of(s) - cut, before, ticks);
    report("big house loses its footing", &m, 1);
    state(s);
    sim_destroy(s);
}

/* The whole world's pieces in one house: what one base can cost at most. It is built, saved and loaded, its
 * stability and rooms are worked out, and then its footing goes. */
static void scene_giant(void) {
    static town giant;
    big_cells = 50; big_storeys = 30; big_only = 1; site_slope = 40;
    build_town(&giant, MAX_PIECES - 200, MAX_PLAYERS);
    big_cells = BIG; big_storeys = BIG_STOREYS; big_only = 0; site_slope = 10;
    sim *s = giant.s;
    sim_stamps_on(s);
    if (!giant.big) { printf("  no place for it\n"); sim_destroy(s); return; }
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    sim_rebuild(s);                              /* as after loading */
    int ticks = 0;
    for (; ticks < 3600 && (ticks < 60 || s->structure_dirty || s->rooms_dirty); ticks++) { drive(&d, s); timed(s, &d, &m); }
    printf("  one house of %d pieces: stability and %d rooms worked out within %d ticks\n", pieces_of(s), s->room_count, ticks);
    report("giant house after loading", &m, 1);
    const int b = (int)base_at(s, giant.sites[0].at), before = pieces_of(s);
    int cut = 0;
    for (int i = 0; i < s->piece_top; i++)
        if (s->pieces[i].used && s->pieces[i].base == b && C.pieces[s->pieces[i].def].shape == SHAPE_FOUNDATION) { piece_destroy(s, (u32)i, NOBODY); cut++; }
    for (ticks = 0; ticks < 7200 && (ticks < 60 || s->structure_dirty); ticks++) { drive(&d, s); timed(s, &d, &m); }
    for (int i = 0; i < 300; i++) { drive(&d, s); timed(s, &d, &m); }
    printf("  %d foundations cut, %d of %d pieces fell within %d ticks\n", cut, before - pieces_of(s) - cut, before, ticks);
    report("giant house loses its footing", &m, 1);
    state(s);
    sim_destroy(s);
}

/* The switch between the generators and 2,000 machines, thrown twice a second */
static void scene_power(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    if (T.big_switch == NONE32 || !s->pieces[T.big_switch].used) { printf("  no switch in the big house\n"); sim_destroy(s); return; }
    const u32 dev = s->pieces[T.big_switch].device;
    int most = 0, least = MAX_DEVICES;
    for (int i = 0; i < 1800; i++) {
        drive(&d, s);
        if (i % 30 == 0 && d.n < (int)COUNT(d.cmd)) d.cmd[d.n++] = (sim_cmd){ .kind = CMD_TOGGLE_DEVICE, .who = 0, .trusted = 1, .a = dev, .slots = NO_SLOTS };
        timed(s, &d, &m);
        const int on = network_info(s, dev, LINK_POWER).devices;
        most = maxi(most, on); least = mini(least, on);
    }
    printf("  %d devices on the line with the switch on and %d with it off, 60 switchings; the networks took %.3f ms a tick on average and %.3f at most\n",
           most, least, (double)m.part[PART_NETWORK] * 1e-6 / m.n, (double)m.most[PART_NETWORK] * 1e-6);
    report("2,000 machines switched", &m, 1);
    sim_destroy(s);
}

/* The strongest raid there is on the big house, its people at home */
static void scene_raid(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    const int b = big_base(s);
    if (b < 0 || b >= MAX_BASES) { printf("  no big house\n"); sim_destroy(s); return; }
    u32 who = 0;
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && s->pieces[i].base == b) { who = s->pieces[i].owner; break; }
    for (int w = 0; w < 24; w++) put_player(s, (u32)w == who ? who : (u32)w, T.sites[0].at.x + (float)(w % 8) * 1.5f - 6, T.sites[0].at.z - T.sites[0].half - 4 - (float)(w / 8) * 1.5f);
    for (int i = 0; i < 60; i++) { drive(&d, s); tick(s, &d); }
    raid_start(s, who, 1000);
    int raiders = 0, most = 0, waves = 0, hits = 0, gone = 0;
    for (int i = 0; i < 9000; i++) {
        if (i == 5) s->bases[b].timer = minf(s->bases[b].timer, 1);          /* no waiting for the warning to run out */
        drive(&d, s);
        timed(s, &d, &m);
        for (int k = 0; k < s->event_count; k++) { hits += s->events[k].kind == EV_HIT_PIECE; gone += s->events[k].kind == EV_PIECE_REMOVED || s->events[k].kind == EV_PIECE_COLLAPSED; }
        if (i % 60) continue;
        raiders = 0;
        for (int k = 0; k < s->creature_top; k++) raiders += s->creatures[k].used && s->creatures[k].raid && s->creatures[k].mode != CM_DEAD;
        most = maxi(most, raiders);
        waves = maxi(waves, s->bases[b].raid - 1);
    }
    printf("  %d waves, %d raiders at once at most, %d blows on pieces, %d pieces gone\n", waves, most, hits, gone);
    report("raid on the big house", &m, 1);
    state(s);
    sim_destroy(s);
}

/* The server starts: the file, then the first ticks, in which everything that is derived gets made */
static void scene_load(void) {
    double load_ms = 0;
    sim *s = town_copy(&load_ms);
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    const double t0 = wall_ms();
    sim_rebuild(s);
    printf("  loading %.0f ms, bodies again %.0f ms\n", load_ms, wall_ms() - t0);
    for (int i = 0; i < 600; i++) { drive(&d, s); timed(s, &d, &m); }
    report("first ticks after loading", &m, 1);
    /* And saving it again: the copy that a server saves from, and the file */
    sim *copy = malloc(sizeof *copy);
    memset(copy, 1, sizeof *copy);
    double copying = 1e9;
    for (int k = 0; k < 5; k++) { const double c0 = wall_ms(); sim_copy_state(s, copy); copying = minf((float)copying, (float)(wall_ms() - c0)); }
    const double s0 = wall_ms();
    if (sim_save(copy, SAVE ".again")) printf("  can't save\n");
    struct stat st = { 0 };
    stat(SAVE ".again", &st);
    printf("  the town: copying the state to save from %.2f ms, saving %.1f MB from the copy %.0f ms\n", copying, (double)st.st_size / 1048576, wall_ms() - s0);
    remove(SAVE ".again");
    free(copy);
    sim_destroy(s);
}

/* The town with nobody in it but the host, then everybody arrives within a minute */
static void scene_join(void) {
    sim *s = town_copy(0);
    static driver d;
    walkers(&d, 60);
    const int all = s->player_top;
    for (int w = 1; w < all; w++) sim_player_leave(s, (u32)w);
    for (int i = 0; i < 120; i++) { drive(&d, s); tick(s, &d); }
    meter m = { 0 };
    int joined = 1;
    double coming = 0, slowest = 0;
    for (int i = 0; i < 3900; i++) {
        if (i % 28 == 0 && joined < all) {
            const double t0 = now_ms();
            joined += sim_player_return(s, (u32)joined) != 0;
            const double ms = now_ms() - t0;
            coming += ms; slowest = maxf((float)slowest, (float)ms);
        }
        drive(&d, s);
        timed(s, &d, &m);
    }
    printf("  %d in the world at the end, coming back took %.3f ms on average and %.3f at worst (not in the ticks below)\n", joined, coming / maxi(joined - 1, 1), slowest);
    report("128 join within a minute", &m, 1);
    state(s);
    sim_destroy(s);
}

/* --- the town on a server ---
 * All 128 connected over a bad line (150 ms each way, 5 % lost), doing what players do. The whole server tick is
 * measured: the simulation, the guard, what everybody is sent. And nobody may be noted by the guard for playing.
 * A minute; ten with ONLINE_TIME=1. */
static void scene_online(void) {
    sim *s = town_copy(0);
    const int all = s->player_top, seconds = getenv("ONLINE_TIME") ? 600 : 60;
    /* everybody's body waits for its owner, known by the key the fixture's clients come with */
    for (int w = 0; w < all; w++) {
        sec_identity id; u8 seed[32] = { (u8)w, (u8)(w >> 8), 77 };
        sec_identity_from_seed(&id, seed);
        memcpy(s->players[w].id, id.pk, SEC_KEY);
    }
    static online O;
    static bots B;
    const net_link wire = { .delay_ms = 150, .jitter_ms = 10, .loss = 0.05f };
    online_start(&O, s, &wire, (server_config){ .guard = { .watch = 1, .decoys = 1, .kick_proven = 1 } });
    B.d = (driver){ .r = rng_seed(7), .kinds = ALL_KINDS & ~KIND(CMD_SLEEP), .every = 60 };
    B.orders = B.strikes = 0;
    double t0 = wall_ms(), join_worst = 0;
    int t = 0;
    for (; t < 90 * SIM_HZ && online_playing(&O) < all; t++) {
        for (int k = 0; k < 2 && O.count < all; k++) { char name[16]; snprintf(name, sizeof name, "Bot %d", O.count); online_join(&O, 0, name); }
        bots_step(&O, &B, s, t);
        const double a = wall_ms();
        server_tick(O.sv);
        join_worst = fmax(join_worst, wall_ms() - a);
        for (int i = 0; i < O.count; i++) { client *const cl = O.cl[i]; if (client_update(cl) == CL_MAKING) client_attach_bare(cl, O.terrain, O.layout); client_tick(cl, &O.in[i], &O.cmd[i], O.has_cmd[i]); O.has_cmd[i] = 0; }
        net_sim_advance(O.net, O.ticks % 3 ? 16667 : 16666);
        O.ticks++;
    }
    int own = 0;
    for (int i = 0; i < O.count; i++) own += O.cl[i] && client_state_of(O.cl[i]) == CL_PLAYING && client_me(O.cl[i]) == (u32)i;
    printf("  %d of %d in after %.1f s of game time (%.1f s here), %d in the body that was theirs; the worst tick while they came %.2f ms\n", online_playing(&O), all, (double)t / SIM_HZ, (wall_ms() - t0) * 1e-3, own, join_worst);
    for (int k = 0; k < 5 * SIM_HZ; k++, t++) { bots_step(&O, &B, s, t); online_step(&O); }       /* the last ones get their surroundings */
    server_stats s0, s1;
    server_get_stats(O.sv, &s0);
    const int n = seconds * SIM_HZ;
    float *each = malloc(sizeof(float) * (size_t)n);
    double sum = 0, worst = 0;
    const u64 orders0 = B.orders, strikes0 = B.strikes;
    t0 = wall_ms();
    for (int k = 0; k < n; k++, t++) {
        bots_step(&O, &B, s, t);
        const double a = wall_ms();
        server_tick(O.sv);
        const double took = wall_ms() - a;
        each[k] = (float)took; sum += took; worst = fmax(worst, took);
        for (int i = 0; i < O.count; i++) { client *const cl = O.cl[i]; client_update(cl); client_tick(cl, &O.in[i], &O.cmd[i], O.has_cmd[i]); O.has_cmd[i] = 0; }
        net_sim_advance(O.net, O.ticks % 3 ? 16667 : 16666);
        O.ticks++;
    }
    const double real = (wall_ms() - t0) * 1e-3;
    server_get_stats(O.sv, &s1);
    qsort(each, (size_t)n, sizeof *each, by_time);
    const double mean = sum / n;
    const int over = mean > GOAL_MEAN || worst > GOAL_WORST;
    missed |= over;
    printf("%-28s mean %6.3f ms  p99 %6.3f  p99.9 %6.3f  worst %6.3f  (goal %.0f / %.0f)%s\n", "town on a server, 128 on a bad line", mean, (double)each[n * 99 / 100], (double)each[(int)((double)n * 0.999)], worst, GOAL_MEAN, GOAL_WORST, over ? "  ABOVE" : "");
    free(each);
    const double per = 1.0 / ((double)seconds * all);
    printf("  %d s of game time in %.0f s: to each %.2f kB/s (positions %.2f, things %.2f, own %.2f, events %.2f, what flies %.2f, who is who %.3f); %llu orders sent, %llu carried out, %llu held back by the limits; "
           "%llu blows and shots by the hunters, %llu looked back for; %llu of %llu input ticks made up\n", seconds, real,
           (double)(s1.snapshot_bytes + s1.thing_bytes + s1.own_bytes + s1.event_bytes + s1.shot_bytes + s1.folk_bytes - s0.snapshot_bytes - s0.thing_bytes - s0.own_bytes - s0.event_bytes - s0.shot_bytes - s0.folk_bytes) * per / 1000,
           (double)(s1.snapshot_bytes - s0.snapshot_bytes) * per / 1000, (double)(s1.thing_bytes - s0.thing_bytes) * per / 1000, (double)(s1.own_bytes - s0.own_bytes) * per / 1000, (double)(s1.event_bytes - s0.event_bytes) * per / 1000,
           (double)(s1.shot_bytes - s0.shot_bytes) * per / 1000, (double)(s1.folk_bytes - s0.folk_bytes) * per / 1000, (unsigned long long)(B.orders - orders0), (unsigned long long)(s1.commands - s0.commands), (unsigned long long)(s1.commands_refused - s0.commands_refused),
           (unsigned long long)(B.strikes - strikes0), (unsigned long long)(s1.rewinds - s0.rewinds), (unsigned long long)(s1.inputs_idle - s0.inputs_idle), (unsigned long long)(s1.inputs - s0.inputs));
    const int found = bots_verdict(O.sv, 1);
    if (found != VERDICT_CLEAR || s1.cases || online_playing(&O) != all) { printf("  PLAYING BY THE RULES WAS NOTED: verdict %d, %llu cases, %d of %d still in\n", found, (unsigned long long)s1.cases, online_playing(&O), all); missed = 1; }
    state(s);
    online_end(&O);                              /* the server took the world over, and takes it along */
}

/* --- memory and saving at the limits --- */

static void scene_full(void) {
    static town full;
    build_town(&full, MAX_PIECES, MAX_PLAYERS);
    sim *s = full.s;
    sim_stamps_on(s);
    wildlife(&full, 880);
    rng r = rng_seed(3);
    for (int i = 0; i < MAX_DROPS; i++) {
        const site *at = &full.sites[rng_below(&r, (u32)full.site_n)];
        drop_spawn(s, stack_make(&C, (int)rng_below(&r, (u32)C.item_count), 1, 50), v3_add(at->at, v3(rng_range(&r, -80, 80), 30, rng_range(&r, -80, 80))), v3(0, 0, 0));
    }
    static driver d;
    walkers(&d, 60);
    meter m = { 0 };
    for (int i = 0; i < 240; i++) { drive(&d, s); tick(s, &d); }
    for (int i = 0; i < 1200; i++) { drive(&d, s); timed(s, &d, &m); }
    int devices = 0, containers = 0, links = 0, drops = 0;
    for (int i = 0; i < s->device_top; i++) devices += s->devices[i].used;
    for (int i = 0; i < s->container_top; i++) containers += s->containers[i].used;
    for (int i = 0; i < s->link_top; i++) links += s->links[i].used;
    for (int i = 0; i < s->drop_top; i++) drops += s->drops[i].used;
    printf("full: %d pieces, %d devices, %d links, %d containers, %d creatures, %d drops\n", pieces_of(s), devices, links, containers, live(s), drops);
    report("world at its limits", &m, 0);

    const char *path = "build/tests/bench_full.sav";
    double best = 1e9;
    for (int k = 0; k < 3; k++) { const double t0 = wall_ms(); if (sim_save(s, path)) printf("  can't save\n"); best = minf((float)best, (float)(wall_ms() - t0)); }
    struct stat st = { 0 };
    stat(path, &st);
    sim *volatile copy = calloc(1, sizeof *copy);
    double whole = 1e9;
    u64 sum = 0;
    double cold = 0;
    for (int k = 0; k < 6; k++) {
        const double t0 = wall_ms();
        sim_copy_state(s, copy);
        const double took = wall_ms() - t0;
        if (!k) cold = took;                     /* the first time the memory is new to the machine */
        whole = minf((float)whole, (float)took);
        sum += copy->tick + copy->pieces[k].def;
    }
    const double t1 = wall_ms();
    if (sim_save(copy, path)) printf("  can't save the copy\n");
    const double from_copy = wall_ms() - t1;
    printf("  sizeof(sim) %.1f MB, save %.1f MB in %.0f ms; copying the state to save from %.2f ms (%.2f the first time), saving the copy %.0f ms%s\n",
           (double)sizeof(sim) / 1048576, (double)st.st_size / 1048576, best, whole, cold, from_copy, sum ? "" : " ");
    free(copy);
    remove(path); for (int k = 1; k <= 3; k++) { char old[80]; snprintf(old, sizeof old, "%s.%d", path, k); remove(old); }
    sim_destroy(s);
}

int main(int argc, char **argv) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    (void)world_flat;
    static const struct { const char *name; void (*run)(void); int town; } scenes[] = {
        { "town", scene_town, 1 }, { "busy", scene_busy, 1 }, { "fight", scene_fight, 1 }, { "collapse", scene_collapse, 1 }, { "power", scene_power, 1 },
        { "raid", scene_raid, 1 }, { "load", scene_load, 1 }, { "join", scene_join, 1 }, { "online", scene_online, 1 }, { "full", scene_full, 0 }, { "giant", scene_giant, 0 },
    };
    int need_town = 0;
    for (size_t k = 0; k < COUNT(scenes); k++) for (int a = 1; a < argc || (argc == 1 && a == 1); a++) need_town |= scenes[k].town && (argc == 1 || !strcmp(argv[a], scenes[k].name));
    if (need_town) {
        const double t0 = wall_ms();
        build_town(&T, TOWN_PIECES, MAX_PLAYERS);
        wildlife(&T, TOWN_CREATURES);
        static driver d;
        tick(T.s, &d);                           /* what stands, stands */
        printf("  %d creatures, built in %.1f s\n", live(T.s), (wall_ms() - t0) * 1e-3);
        if (sim_save(T.s, SAVE)) { printf("can't save the town\n"); return 1; }
        town_ground = malloc(sizeof *town_ground);
        memcpy(town_ground, T.s->ground, sizeof *town_ground);
        sim_destroy(T.s);
        T.s = 0;
    }
    for (size_t k = 0; k < COUNT(scenes); k++) {
        int wanted = argc == 1;
        for (int a = 1; a < argc; a++) wanted |= !strcmp(argv[a], scenes[k].name);
        if (wanted) { scenes[k].run(); fflush(stdout); }
    }
    remove(SAVE); for (int k = 1; k <= 3; k++) { char old[80]; snprintf(old, sizeof old, "%s.%d", SAVE, k); remove(old); }
    printf("bench-sim: %s\n", missed ? "ABOVE THE GOAL" : "ok");
    return missed != 0;
}
