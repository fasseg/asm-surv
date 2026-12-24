/* What a raid does to the first wooden hut: its strength as the base's worth and the day make it, from the announcement
 * to its end. Real content on flat ground. RAID_TABLE=1 prints every case. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"

enum { HIDES, ABSENT, FIGHTS };                     /* what the owner does: sits inside, is 100 m away, stands in the door with a spear */
static const char *const does[] = { "sits inside", "is away", "fights" };
typedef struct outcome { float strength, notice, warned, lasted, first; int raiders, flying, armed, waves, pieces, lost, walls_lost, dead, beaten, over; char last[96]; } outcome;

static u32 put(sim *s, driver *d, const char *id, vec3 pos, float yaw) {
    s->players[0].body.pos = v3_add(pos, v3(0.5f, 1, 1)); s->players[0].body.vel = v3(0, 0, 0);
    order(d, 0, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .yaw = yaw, .slots = NO_SLOTS });
    tick(s, d);
    u32 index = NONE32;
    CHECK(saw(s, EV_PIECE_PLACED, 0, &index), "%s: %s", id, told(s, 0));
    return index;
}
/* As the manual has it: 3 x 2, walls, a door, a roof, and what the first days bring */
static float hut_x;                                 /* where the hut stands */
static vec3 hut(sim *s, driver *d) {
    const vec3 o = v3_add(ground_at(s, hut_x, 0), v3(0, 0.3f, 0));
    for (int z = 0; z < 2; z++) for (int x = 0; x < 3; x++) put(s, d, "foundation_wood", v3_add(o, v3(3.0f * (float)x, 0, 3.0f * (float)z)), 0);
    for (int x = 0; x < 3; x++) for (int side = 0; side < 2; side++) {
        const vec3 at = v3_add(o, v3(3.0f * (float)x, 0, side ? 4.5f : -1.5f));
        put(s, d, x == 1 && side ? "doorway_wood" : "wall_wood", at, 0);
        if (x == 1 && side) put(s, d, "door_wood", at, 0);
    }
    for (int z = 0; z < 2; z++) for (int side = 0; side < 2; side++) put(s, d, "wall_wood", v3_add(o, v3(side ? 7.5f : -1.5f, 0, 3.0f * (float)z)), PI_F / 2);
    for (int z = 0; z < 2; z++) for (int x = 0; x < 3; x++) put(s, d, "floor_wood", v3_add(o, v3(3.0f * (float)x, 3, 3.0f * (float)z)), 0);
    put(s, d, "campfire", v3_add(o, v3(6.6f, 0, 3.6f)), 0);
    put(s, d, "workbench", v3_add(o, v3(6, 0, -0.6f)), 0);
    put(s, d, "chest_wood", v3_add(o, v3(-0.6f, 0, 3.6f)), 0);
    s->players[0].bed_piece = put(s, d, "bed_roll", v3_add(o, v3(0, 0, 0)), 0);
    return o;
}
static int standing(const sim *s, int walls) {
    int n = 0;
    for (int i = 0; i < s->piece_top; i++) {
        if (!s->pieces[i].used) continue;
        const int shape = C.pieces[s->pieces[i].def].shape;
        n += (!walls || shape == SHAPE_WALL || shape == SHAPE_DOORWAY || shape == SHAPE_DOOR);
    }
    return n;
}
/* strength 0: the world says when and how strong */
static u32 stood;                                   /* how many raids the owner has stood through before */
static outcome raid(u64 seed, int day, float strength, int what, const char *weapon) {
    sim *s = world_flat(seed);
    driver d = { .r = rng_seed(seed) };
    s->layout->node_count = s->layout->loot_count = s->layout->poi_count = 0;
    s->cheats.no_weather = 1;
    float density[MAX_CREATURE_DEFS];
    for (int i = 0; i < C.creature_count; i++) { density[i] = C.creatures[i].density; C.creatures[i].density = 0; }
    player *const p = &s->players[0];
    p->stats.raids_survived = stood;
    p->cheats.build_free = p->cheats.god = p->cheats.noclip = 1;
    const vec3 o = hut(s, &d);
    outcome r = { .pieces = standing(s, 0), .first = -1 };
    const int walls = standing(s, 1);
    s->time = ((double)day - 0.33 + 0.4) * DAY_SECONDS;
    p->body.pos = what == ABSENT ? ground_at(s, 90, 40) : v3_add(o, v3(3, 0.05f, what == FIGHTS ? 3.2f : 0.5f));
    if (what == FIGHTS && weapon) { p->bag[0] = stack_make(&C, item_of(weapon), 1, 50); p->hotbar = 0; }
    p->cheats.noclip = 0; p->body.vel = v3(0, 0, 0);
    p->cheats.god = what == ABSENT;
    p->life = (survival){ .health = 100, .stamina = 100, .food = 100, .water = 100, .body_temp = 37 };
    if (strength > 0) raid_start(s, 0, strength); else s->bases[0].heat = 100;
    int begun = 0, warned = 0;
    for (int t = 0; t < 560 * SIM_HZ; t++) {
        d.in[0] = (sim_input){ .yaw = p->yaw, .pitch = 0 };
        if (what == FIGHTS && !p->life.dead) {          /* strikes at what comes within reach, does not run after it */
            float best = 12; int at = -1;
            for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].mode != CM_DEAD && v3_dist(s->creatures[i].body.pos, p->body.pos) < best) { best = v3_dist(s->creatures[i].body.pos, p->body.pos); at = i; }
            if (at >= 0) {
                const creature *const c = &s->creatures[at];
                const vec3 to = v3_sub(v3_add(c->body.pos, v3(0, C.creatures[c->def].height * 0.6f, 0)), player_eye(s, 0));
                d.in[0].yaw = atan2f(-to.x, -to.z); d.in[0].pitch = atan2f(to.y, hypotf(to.x, to.z)); d.in[0].attack = best < 3;
            }
        }
        const int was = s->bases[0].raid;
        tick(s, &d);
        if (!warned && s->bases[0].raid) { warned = 1; r.strength = s->bases[0].heat; r.warned = (float)t * SIM_DT; int said = 0; for (int i = 0; i < s->event_count; i++) said += s->events[i].kind == EV_MESSAGE && strstr(s->events[i].text, "omeone is coming"); CHECK(said == 1 || strength > 0, "not announced"); }
        for (int i = 0; i < s->event_count; i++) {
            if (s->events[i].kind == EV_RAID_START) { begun = t; r.waves = s->events[i].id; }
            if (s->events[i].kind == EV_MESSAGE && s->events[i].to != 0) snprintf(r.last, sizeof r.last, "%s", s->events[i].text);
            if (s->events[i].kind == EV_RAID_END) { r.over = 1; r.beaten = s->events[i].value > 0; }
        }
        if (begun) { int n = 0; for (int i = 0; i < s->creature_top; i++) n += s->creatures[i].used && s->creatures[i].raid && s->creatures[i].mode != CM_DEAD; r.raiders = maxi(r.raiders, n); }
        for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].raid) { r.flying |= C.creatures[s->creatures[i].def].flying; r.armed |= C.creatures[s->creatures[i].def].attack == ATTACK_GUN; }
        if (begun == t && t) r.notice = (float)t * SIM_DT - r.warned;
        if (r.first < 0 && standing(s, 0) < r.pieces) r.first = (float)(t - begun) * SIM_DT;
        if (was && !s->bases[0].raid) { r.lasted = (float)(t - begun) * SIM_DT; break; }
    }
    r.lost = r.pieces - standing(s, 0); r.walls_lost = walls - standing(s, 1); r.dead = p->life.dead;
    if (getenv("RAID_TABLE")) printf("seed %llu day %d strength %4.1f, owner %-11s %-12s: %2.0f s notice, %d waves, %2d raiders at once%s%s, over after %3.0f s (%s), %2d of %d pieces lost, %2d of %d walls and doors, first after %3.0f s%s: %s\n", (unsigned long long)seed, day + 1, (double)r.strength,
        does[what], weapon ? weapon : "", (double)r.notice, r.waves, r.raiders, r.flying ? ", flyers" : "", r.armed ? ", guns" : "", (double)r.lasted, !r.over ? "never" : r.beaten ? "beaten" : "they leave", r.lost, r.pieces, r.walls_lost, walls, (double)r.first, r.dead ? ", dead" : "", r.last);
    for (int i = 0; i < C.creature_count; i++) C.creatures[i].density = density[i];
    sim_destroy(s);
    return r;
}

/* A hut 60 m from the edge of the world, as one by the sea would stand: on one side nothing can come. How many raiders the first wave brings */
static int edge_raid(u64 seed) {
    sim *s = world_flat(seed);
    driver d = { .r = rng_seed(seed) };
    s->layout->node_count = s->layout->loot_count = s->layout->poi_count = 0;
    s->cheats.no_weather = 1;
    float density[MAX_CREATURE_DEFS];
    for (int i = 0; i < C.creature_count; i++) { density[i] = C.creatures[i].density; C.creatures[i].density = 0; }
    player *const p = &s->players[0];
    p->cheats.build_free = p->cheats.god = p->cheats.noclip = 1;
    hut_x = WORLD_HALF - 60;
    const vec3 o = hut(s, &d);
    hut_x = 0;
    p->body.pos = v3_add(o, v3(3, 0.05f, 0.5f)); p->body.vel = v3(0, 0, 0); p->cheats.noclip = 0;
    raid_start(s, 0, 4);
    int most = 0;
    for (int t = 0; t < 64 * SIM_HZ; t++) {
        d.in[0] = (sim_input){ .yaw = p->yaw };
        tick(s, &d);
        int n = 0;
        for (int i = 0; i < s->creature_top; i++) n += s->creatures[i].used && s->creatures[i].raid;
        most = maxi(most, n);
    }
    for (int i = 0; i < C.creature_count; i++) C.creatures[i].density = density[i];
    sim_destroy(s);
    return most;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    for (u64 seed = 1; seed <= 24; seed++) { const int n = edge_raid(seed); CHECK(n >= 1, "seed %llu: a raid by the world's edge brought %d raiders", (unsigned long long)seed, n); }
    if (getenv("RAID_TABLE")) {
        for (stood = 0; stood < 8; stood++) for (int what = 0; what < 3; what++) for (u64 seed = 1; seed <= 6; seed++) raid(seed, 2 + 2 * (int)stood, 0, what, what == FIGHTS ? "spear_stone" : 0);
        for (u64 seed = 1; seed <= 3; seed++) raid(seed, 1, 40, ABSENT, 0);
    }
    /* The first raid: two on foot with a minute's notice, whom somebody with a stone spear can beat. They break in, do some
     * damage and go. Most of the hut stands, whatever its owner does */
    stood = 0;
    int fell = 0;
    for (int what = 0; what < 3; what++) for (u64 seed = 1; seed <= (what == FIGHTS ? 6 : 2); seed++) {
        const outcome r = raid(seed, 2, 0, what, what == FIGHTS ? "spear_stone" : 0);
        CHECK(r.strength > 3 && r.strength < 5 && r.waves == 1 && r.raiders >= 1 && r.raiders <= 2 && !r.flying && !r.armed, "strength %.1f, %d waves, %d raiders%s%s", (double)r.strength, r.waves, r.raiders, r.flying ? ", flyers" : "", r.armed ? ", guns" : "");
        CHECK(r.notice > 59 && r.notice < 61, "%.0f s notice", (double)r.notice);
        CHECK(r.lost <= 7 && r.walls_lost <= 4, "%d of %d pieces lost, %d walls", r.lost, r.pieces, r.walls_lost);
        CHECK(r.over && r.lasted < 425 && r.warned < 60, "%s after %.0f s: %s", r.over ? "over" : "not over", (double)r.lasted, r.last);
        fell += what == FIGHTS && r.dead;
    }
    CHECK(fell <= 1, "%d of 6 who fought with a spear died", fell);
    /* Whoever lives in the world for long without a raid still begins with a small one; the next ones grow */
    float last = 0;
    for (stood = 0; stood < 7; stood++) {
        const outcome r = raid(1, 20, 0, ABSENT, 0);
        CHECK(r.strength > last && (stood > 0 || r.strength < 5) && (stood > 3 || !r.flying) && (stood > 1 || !r.armed), "raid %u: strength %.1f after %.1f%s%s", stood + 1, (double)r.strength, (double)last, r.flying ? ", flyers" : "", r.armed ? ", guns" : "");
        last = r.strength;
    }
    CHECK(last > 20, "the seventh raid: strength %.1f", (double)last);
    /* Later ones are worse, and a strong one takes the hut down */
    const outcome tenth = raid(1, 9, 0, ABSENT, 0), strong = raid(1, 9, 40, ABSENT, 0);
    CHECK(tenth.strength > 11 && tenth.lost > 5 && tenth.raiders > 3, "on day 10: strength %.1f, %d lost", (double)tenth.strength, tenth.lost);
    CHECK(strong.waves == 4 && strong.lost > 15, "strength 40: %d waves, %d lost", strong.waves, strong.lost);
    if (g_fails) { printf("raid: %d failures\n", g_fails); return 1; }
    puts("raid: ok");
    return 0;
}
