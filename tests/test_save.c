#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)
#define PATH "build/tests/save/world.sav"

static content g_c, g_other;

/* Flat ground: quick to make, and everything else in the world is real */
static sim *make_gen(const content *c, u64 seed, world_map map, int gen) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) exit(1);
    t->seed = seed; t->map = (u8)map; t->gen = (u8)gen;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = 20; t->splat[i] = 15u << 4 * GROUND_GRASS; t->biome[i] = map == MAP_DRY ? BIOME_SAVANNA : BIOME_FOREST; }
    return sim_create_on(c, seed, t);
}
static sim *make_on(const content *c, u64 seed, world_map map) { return make_gen(c, seed, map, 0); }
static sim *make_sim(const content *c, u64 seed) { return make_on(c, seed, MAP_REGION); }

/* Presses every button at random, so that all parts of the state get used */
static void play(sim *s, int ticks, u64 seed) {
    rng r = rng_seed(seed);
    sim_input in = { 0 };
    for (int i = 0; i < ticks; i++) {
        if (i % 20 == 0) in = (sim_input){ rng_range(&r, -1, 1), rng_range(&r, -1, 1), rng_range(&r, -3, 3), rng_range(&r, -1.2f, 0.3f), rng_below(&r, 5) == 0, rng_below(&r, 2) != 0, rng_below(&r, 6) == 0, rng_below(&r, 2) != 0, rng_below(&r, 4) == 0 };
        sim_cmd cmd[2];
        for (int k = 0; k < 2; k++) {
            cmd[k] = (sim_cmd){ .kind = (u16)rng_below(&r, CMD_SLEEP), .a = rng_below(&r, 60), .b = rng_below(&r, 60), .n = rng_below(&r, 4), .yaw = 0 };
            for (int j = 0; j < 6; j++) cmd[k].slots[j] = NONE16;
            const float away = rng_range(&r, 2, 5), side = rng_range(&r, -3, 3);
            cmd[k].pos = v3_add(s->players[0].body.pos, v3(away, 0, side));
            if (rng_below(&r, 3) == 0) { cmd[k].kind = CMD_BUILD; cmd[k].a = rng_below(&r, (u32)s->c->piece_count); }
            if (cmd[k].kind == CMD_CRAFT) { cmd[k].a = rng_below(&r, (u32)s->c->recipe_count); cmd[k].b = rng_below(&r, 2) ? NONE32 : rng_below(&r, 40); }
        }
        if (i % 50 == 7) player_give(s, 0, stack_make(s->c, (int)rng_below(&r, (u32)s->c->item_count), 1 + (int)rng_below(&r, 5), (int)rng_below(&r, 101)));
        if (i % 90 == 11) drop_spawn(s, stack_make(s->c, (int)rng_below(&r, (u32)s->c->item_count), 1, 60), v3_add(s->players[0].body.pos, v3(6, 2, 0)), v3(1, 1, 0));
        if (i % 200 == 13) creature_spawn(s, (int)rng_below(&r, (u32)s->c->creature_count), v3_add(s->players[0].body.pos, v3(rng_range(&r, -20, 20), 0, 25)), 0);
        s->players[0].life.health = 100;
        sim_tick(s, &in, 1, cmd, 2);
    }
}

static u8 *read_all(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) { *size = 0; return calloc(1, 1); }
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    u8 *data = malloc(*size + 1);
    if (!data || fread(data, 1, *size, f) != *size) exit(1);
    fclose(f);
    return data;
}
static void write_all(const char *path, const u8 *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 1, size, f) != size) exit(1);
    fclose(f);
}
static u32 crc_of(const u8 *d, size_t n) { u32 c = ~0u; while (n--) { c ^= *d++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0); } return ~c; }
/* Makes the sums right again, so that a changed file gets past them */
static void fix_sums(u8 *d, size_t size) {
    for (size_t at = 8; at + 12 <= size;) {
        u32 tag, n;
        memcpy(&tag, d + at, 4); memcpy(&n, d + at + 4, 4);
        if (n > size - at - 12) return;
        const u32 crc = crc_of(d + at + 12, n) ^ tag;
        memcpy(d + at + 8, &crc, 4);
        at += 12 + n;
    }
}

static void count_state(const sim *s) {
    int n[8] = { 0 };
    for (int i = 0; i < s->piece_top; i++) n[0] += s->pieces[i].used;
    for (int i = 0; i < s->device_top; i++) { n[1] += s->devices[i].used; n[7] += s->devices[i].used && s->devices[i].queue[0].count; }
    for (int i = 0; i < s->link_top; i++) n[2] += s->links[i].used;
    for (int i = s->layout->loot_count; i < s->container_top; i++) n[3] += s->containers[i].used;
    for (int i = 0; i < MAX_CREATURES; i++) n[4] += s->creatures[i].used;
    for (int i = 0; i < MAX_DROPS; i++) n[5] += s->drops[i].used;
    for (int i = 0; i < MAX_PROJECTILES; i++) n[6] += s->projectiles[i].used;
    printf("state: %d pieces, %d devices (%d busy), %d links, %d containers + %d loot, %d creatures, %d drops, %d projectiles, %d rooms, %d nodes\n", n[0], n[1], n[7], n[2], n[3], s->layout->loot_count, n[4], n[5], n[6], s->room_count, s->layout->node_count);
    CHECK(n[0] > 5 && n[1] > 2 && n[4] > 0);
}

static void test_round_trip(sim *a, sim *b) {
    char error[128] = "x";
    const u64 before = sim_hash(a);
    CHECK(sim_save(a, PATH) == 0 && sim_hash(a) == before);
    u64 seed = 0;
    double when = 0;
    CHECK(!save_peek(PATH, &seed, 0, 0, &when) && seed == a->seed && when == a->time);
    CHECK(sim_load(b, PATH, error, sizeof error) == 0 && !error[0]);
    CHECK(sim_hash(b) == before);
    /* Saving the loaded game gives the same file */
    CHECK(sim_save(b, "build/tests/save/again.sav") == 0);
    size_t n, m;
    u8 *x = read_all(PATH, &n), *y = read_all("build/tests/save/again.sav", &m);
    CHECK(n == m && !memcmp(x, y, n));
    printf("save: %zu bytes\n", n);
    free(x); free(y);
    /* Both go on alike */
    CHECK(sim_load(a, PATH, error, sizeof error) == 0);
    for (int i = 0; i < 10; i++) {
        play(a, 30, 100 + (u64)i); play(b, 30, 100 + (u64)i);
        if (sim_hash(a) != sim_hash(b)) { printf("two loaded games differ after %d ticks\n", (i + 1) * 30); g_fails++; break; }
    }
    /* A running game against its loaded copy. The order of physics bodies is not saved and shifts contacts by a hair,
     * so the running one gets fresh bodies too. */
    CHECK(sim_save(a, PATH) == 0 && sim_load(b, PATH, error, sizeof error) == 0);
    sim_rebuild(a);
    for (int i = 0; i < 10; i++) {
        play(a, 30, 200 + (u64)i); play(b, 30, 200 + (u64)i);
        if (sim_hash(a) != sim_hash(b)) { printf("a loaded game differs from the running one after %d ticks\n", (i + 1) * 30); g_fails++; break; }
    }
}

/* Random play rarely gets this far */
static void add_rare_state(sim *s) {
    int found[4], n = 0;
    for (int i = 0; i < s->device_top && n < 4; i++) if (s->devices[i].used) found[n++] = i;
    if (n < 4) { CHECK(!"enough devices"); return; }
    for (int k = 0; k < 3; k++) s->links[k * 5] = (link){ .used = 1, .kind = (u8)k, .a = (u16)found[k], .b = (u16)found[k + 1] };
    s->link_top = 11;
    device *d = &s->devices[found[3]];
    for (int q = 0; q < 2; q++) { d->queue[q].recipe = (u16)(q + 3); d->queue[q].count = 2; for (int k = 0; k < 6; k++) d->queue[q].inputs[k] = k < 2 ? stack_make(s->c, k, 2, 40) : EMPTY_STACK; }
    s->players[0].craft[0].recipe = 1; s->players[0].craft[0].count = 3; s->players[0].craft[0].progress = 0.4f;
    for (int k = 0; k < 6; k++) s->players[0].craft[0].inputs[k] = k ? EMPTY_STACK : stack_make(s->c, 1, 3, 70);
    s->projectiles[3] = (projectile){ .used = 1, .from_player = 1, .kind = PROJ_SPEAR, .pos = v3_add(s->players[0].body.pos, v3(0, 30, 0)), .vel = { 1, 2, 3 }, .damage = 5, .life = 4, .gravity = 9, .item = NONE16, .thrown = stack_make(s->c, 2, 1, 33) };
    s->players[0].bag[7] = stack_make(s->c, 4, 1, 90);
    s->players[0].bag[7].parts[1] = (part_ref){ 6, 1, 55 };
    s->players[0].bag[7].charge = 77;
    s->nodes[5].gone = 1; s->nodes[5].respawn = 500; s->nodes[9].hp = 0.5f;
    s->players[0].known[0] = 1; s->players[0].known[3] = 2;
    s->rooms[2] = (room){ .used = 1, .airtight = 1, .cells = 4, .max = { 3, 3, 3 }, .temperature = 21, .clean = 0.5f };
    s->room_count = 3;
    sim_tops(s);                                 /* a projectile was put in by hand */
}

static void test_rare_state(sim *a, sim *b) {
    char error[128];
    add_rare_state(a);
    CHECK(sim_save(a, PATH) == 0 && sim_load(b, PATH, error, sizeof error) == 0 && sim_hash(a) == sim_hash(b));
    CHECK(b->links[5].used && b->links[5].a == a->links[5].a && b->room_count == 3 && b->rooms[2].temperature == 21 && b->nodes[5].gone && b->players[0].known[3] == 2);
    CHECK(b->players[0].bag[7].charge == 77 && b->players[0].bag[7].parts[1].item == 6 && b->projectiles[3].thrown.quality == 33 && b->players[0].craft[0].count == 3);
}

/* What a server saves from: a copy of the state, taken between two ticks. The file is the same, byte for byte */
static void test_copy(sim *s) {
    sim *copy = malloc(sizeof *copy);
    memset(copy, 0xa5, sizeof *copy);                        /* what is not copied is not read either */
    sim_copy_state(s, copy);
    CHECK(sim_hash(copy) == sim_hash(s));
    const u64 then = sim_hash(s);
    play(s, 40, 77);                                         /* the game goes on, the copy is what it was */
    CHECK(sim_hash(s) != then && sim_hash(copy) == then);
    sim_copy_state(s, copy);
    size_t size_a, size_b;
    CHECK(sim_save(s, PATH) == 0 && sim_save(copy, "build/tests/save/copy.sav") == 0);
    u8 *a = read_all(PATH, &size_a), *b = read_all("build/tests/save/copy.sav", &size_b);
    CHECK(a && b && size_a == size_b && !memcmp(a, b, size_a));
    free(a); free(b); free(copy);
    remove("build/tests/save/copy.sav");
}

static void test_refusal(sim *s) {
    char error[128];
    const u64 before = sim_hash(s);
    CHECK(sim_load(s, "build/tests/save/none.sav", error, sizeof error) == -1 && error[0]);
    CHECK(save_peek("build/tests/save/none.sav", 0, 0, 0, 0) == -1);
    CHECK(sim_save(s, "build/tests/none/x.sav") == -1);
    sim *other = make_sim(&g_c, 77);
    CHECK(sim_save(other, "build/tests/save/other.sav") == 0);
    sim_destroy(other);
    CHECK(sim_load(s, "build/tests/save/other.sav", error, sizeof error) == -1 && strstr(error, "world"));
    CHECK(sim_load(s, "build/tests/save/other.sav", 0, 0) == -1);
    CHECK(sim_hash(s) == before);
}

/* Makes an older file of a new one: the head chunk without its last `less` bytes. Returns its size */
static size_t older(u8 *file, size_t n, u32 version, u32 less) {
    u32 head;
    memcpy(&head, file + 12, 4);
    memmove(file + 20 + head - less, file + 20 + head, n - 20 - head);
    head -= less;
    memcpy(file + 4, &version, 4); memcpy(file + 12, &head, 4);
    fix_sums(file, n - less);
    return n - less;
}

/* The file says which map its world is since version 5. A file of version 4 had no map: it is the region, the only one
 * there was. And a world of the basin comes back as one, and goes into no other. */
static void test_maps(sim *a) {
    char error[128] = "";
    const char *old_path = "build/tests/save/v4.sav";
    world_map map = MAP_COUNT;
    int gen = 9;
    u64 seed = 0;
    size_t n;
    const u64 before = sim_hash(a);
    CHECK(sim_save(a, PATH) == 0 && !save_peek(PATH, &seed, &map, &gen, 0) && map == MAP_REGION && seed == a->seed);
    u8 *file = read_all(PATH, &n);
    u32 version, head, last;
    memcpy(&version, file + 4, 4); memcpy(&head, file + 12, 4); memcpy(&last, file + 20 + 32, 4);
    CHECK(n > 64 && version == 6 && head == 40 && last == MAP_REGION);
    n = older(file, n, 4, 8);
    write_all(old_path, file, n);
    free(file);
    sim *old = make_sim(&g_c, a->seed);
    map = MAP_COUNT;
    CHECK(!save_peek(old_path, &seed, &map, &gen, 0) && map == MAP_REGION && seed == a->seed);
    CHECK(sim_load(old, old_path, error, sizeof error) == 0 && sim_hash(old) == before && old->weather.map == MAP_REGION);
    sim_destroy(old);

    sim *dry = make_on(&g_c, a->seed, MAP_DRY), *again = make_on(&g_c, a->seed, MAP_DRY);
    CHECK(dry->weather.map == MAP_DRY && dry->ground->map == MAP_DRY);
    play(dry, 200, 3);
    CHECK(sim_save(dry, PATH) == 0 && !save_peek(PATH, &seed, &map, &gen, 0) && map == MAP_DRY && seed == dry->seed);
    CHECK(sim_load(again, PATH, error, sizeof error) == 0 && sim_hash(again) == sim_hash(dry) && again->weather.map == MAP_DRY);
    CHECK(sim_load(a, PATH, error, sizeof error) == -1 && strstr(error, "world") && sim_hash(a) == before);   /* same seed, other map */
    CHECK(sim_load(again, old_path, error, sizeof error) == -1 && strstr(error, "world"));
    /* the basin's file as version 4 would be a region: refused by the basin, and a weather that says otherwise is damage */
    file = read_all(PATH, &n);
    memcpy(file + 20 + 32, &(u32){ MAP_REGION }, 4);
    fix_sums(file, n);
    write_all(old_path, file, n);
    free(file);
    CHECK(sim_load(again, old_path, error, sizeof error) == -1 && sim_load(a, old_path, error, sizeof error) == -1 && sim_hash(a) == before);
    sim_destroy(dry); sim_destroy(again);
    remove(old_path);
}

/* ... and since version 6 which gen of its map. A file of before has ground of gen 0, which only a world of gen 0 is */
static void test_gens(sim *a) {
    char error[128] = "";
    const char *old_path = "build/tests/save/v5.sav";
    world_map map = MAP_COUNT;
    int gen = 9;
    size_t n;
    const u64 before = sim_hash(a);
    sim *dry = make_on(&g_c, a->seed, MAP_DRY), *new_ = make_gen(&g_c, a->seed, MAP_DRY, 1), *again = make_gen(&g_c, a->seed, MAP_DRY, 1);
    play(dry, 100, 3);
    CHECK(sim_save(dry, PATH) == 0 && !save_peek(PATH, 0, &map, &gen, 0) && map == MAP_DRY && gen == 0);
    u8 *file = read_all(PATH, &n);
    n = older(file, n, 5, 4);
    write_all(old_path, file, n);
    free(file);
    const u64 was = sim_hash(dry), fresh = sim_hash(new_);
    gen = 9;
    CHECK(!save_peek(old_path, 0, &map, &gen, 0) && map == MAP_DRY && gen == 0);
    CHECK(sim_load(dry, old_path, error, sizeof error) == 0 && sim_hash(dry) == was && dry->gen == 0);
    CHECK(sim_load(new_, old_path, error, sizeof error) == -1 && strstr(error, "world") && sim_hash(new_) == fresh);
    CHECK(sim_load(new_, PATH, error, sizeof error) == -1 && strstr(error, "world") && sim_hash(new_) == fresh);
    /* A new one comes back as such, also from a copy that has no ground, as the server saves */
    play(new_, 100, 4);
    sim *copy = calloc(1, sizeof *copy);
    sim_copy_state(new_, copy);
    CHECK(sim_save(copy, PATH) == 0 && !save_peek(PATH, 0, &map, &gen, 0) && map == MAP_DRY && gen == 1);
    free(copy);
    CHECK(sim_load(again, PATH, error, sizeof error) == 0 && sim_hash(again) == sim_hash(new_) && again->gen == 1);
    CHECK(sim_load(dry, PATH, error, sizeof error) == -1 && strstr(error, "world") && sim_hash(dry) == was);
    CHECK(sim_hash(a) == before);
    /* a gen there is not yet */
    file = read_all(PATH, &n);
    memcpy(file + 20 + 36, &(u32){ WORLD_GEN + 1 }, 4);
    fix_sums(file, n);
    write_all(old_path, file, n);
    free(file);
    CHECK(save_peek(old_path, 0, &map, &gen, 0) == -1 && sim_load(again, old_path, error, sizeof error) == -1);
    sim_destroy(dry); sim_destroy(new_); sim_destroy(again);
    remove(old_path);
}

static void test_backups(sim *s) {
    const char *names[] = { PATH, PATH ".1", PATH ".2", PATH ".3" };
    double times[5];
    for (int i = 0; i < 5; i++) { s->time += 10; times[i] = s->time; CHECK(sim_save(s, PATH) == 0); }
    for (int i = 0; i < 4; i++) { double t = 0; CHECK(!save_peek(names[i], 0, 0, 0, &t) && t == times[4 - i]); }
    struct stat st;
    CHECK(stat(PATH ".4", &st) && stat(PATH ".tmp", &st));
}

static void test_damage(sim *s) {
    enum { FLIPS = 250, CUTS = 120, FORGED = 500 };
    char error[128];
    size_t n;
    CHECK(sim_save(s, PATH) == 0);
    u8 *good = read_all(PATH, &n), *bad = malloc(n);
    if (!bad) exit(1);
    const u64 before = sim_hash(s);
    rng r = rng_seed(4);
    const char *path = "build/tests/save/bad.sav";
    for (int i = 0; i < FLIPS; i++) {
        memcpy(bad, good, n);
        bad[i < 60 ? (size_t)i : rng_below(&r, (u32)n)] ^= (u8)(1 << rng_below(&r, 8));
        write_all(path, bad, n);
        save_peek(path, 0, 0, 0, 0);
        if (sim_load(s, path, error, sizeof error) != -1) { printf("flipped bit accepted\n"); g_fails++; }
    }
    for (int i = 0; i < CUTS; i++) {
        const size_t cut = i < 60 ? (size_t)i : i < 80 ? n - 1 - (size_t)(i - 60) : rng_below(&r, (u32)n);
        write_all(path, good, cut);
        save_peek(path, 0, 0, 0, 0);
        if (sim_load(s, path, error, sizeof error) != -1) { printf("file of %zu bytes accepted\n", cut); g_fails++; }
    }
    CHECK(sim_hash(s) == before);
    /* Wrong contents with correct sums */
    int accepted = 0;
    const clock_t start = clock();
    for (int i = 0; i < FORGED && clock() - start < 40 * CLOCKS_PER_SEC; i++) {
        memcpy(bad, good, n);
        /* Half of the time into one small chunk, or the large ones get it all */
        size_t from = 8, size = n - 8;
        if (i % 2) {
            size_t at = 8;
            for (u32 skip = rng_below(&r, 15); skip; skip--) { u32 len; memcpy(&len, good + at + 4, 4); at += 12 + len; }
            u32 len; memcpy(&len, good + at + 4, 4);
            if (len) { from = at + 12; size = len; }
        }
        for (u32 k = 1 + rng_below(&r, 6); k; k--) {
            const size_t at = from + rng_below(&r, (u32)size);
            if (rng_below(&r, 3)) bad[at] = (u8)rng_u32(&r);
            else for (size_t j = at; j < at + 4 && j < n; j++) bad[j] = rng_below(&r, 2) ? 0xff : (u8)rng_u32(&r);
        }
        fix_sums(bad, n);
        write_all(path, bad, n);
        const u64 h = sim_hash(s);
        if (sim_load(s, path, error, sizeof error)) CHECK(sim_hash(s) == h);
        else { accepted++; play(s, 4, (u64)i); }
    }
    printf("forged files: %d accepted and played\n", accepted);
    CHECK(sim_load(s, PATH, error, sizeof error) == 0 && sim_hash(s) == before);
    free(good); free(bad);
}

static void test_changed_content(sim *s) {
    char error[128];
    const int last = g_c.item_count - 1;
    s->players[0].bag[0] = stack_make(&g_c, 2, 3, 50);
    s->players[0].bag[1] = stack_make(&g_c, last, 1, 50);
    s->players[0].bag[2] = stack_make(&g_c, 5, 1, 50);
    s->players[0].studied[2] = 1;
    s->players[0].studied[last] = 0;
    CHECK(sim_save(s, PATH) == 0);
    g_other = g_c;
    const item_def moved = g_other.items[2];
    g_other.items[2] = g_other.items[last];
    g_other.items[last] = moved;
    strcpy(g_other.items[5].id, "something_new");
    int gone = -1, pieces = 0, pieces_after = 0;
    for (int i = s->piece_top - 1; i > 0 && gone < 0; i--) if (s->pieces[i].used && s->pieces[i].device != NONE16) gone = s->pieces[i].def;
    if (gone >= 0) strcpy(g_other.pieces[gone].id, "vanished");
    for (int i = 0; i < s->piece_top; i++) pieces += s->pieces[i].used && s->pieces[i].def != gone;
    sim *b = make_sim(&g_other, s->seed);
    CHECK(sim_load(b, PATH, error, sizeof error) == 0);
    CHECK(b->players[0].bag[0].item == last && b->players[0].bag[0].count == 3 && b->players[0].bag[1].item == 2 && stack_empty(&b->players[0].bag[2]));
    CHECK(b->players[0].studied[last] == 1 && b->players[0].studied[2] == 0);
    for (int i = 0; i < b->piece_top; i++) pieces_after += b->pieces[i].used;
    CHECK(pieces == pieces_after);
    for (int i = 0; i < b->device_top; i++) if (b->devices[i].used) CHECK(b->pieces[b->devices[i].piece].used);
    play(b, 60, 1);
    sim_destroy(b);
}

int main(void) {
    mkdir("build/tests/save", 0755);
    if (content_load(&g_c, "common/data")) { printf("content: %s\n", g_c.error); return 1; }
    sim *a = make_sim(&g_c, 42), *b = make_sim(&g_c, 42);
    a->players[0].cheats.build_free = a->players[0].cheats.craft_free = 1;
    CHECK(sim_hash(a) != 0);
    play(b, 50, 9);
    play(a, 1500, 1);
    count_state(a);
    test_round_trip(a, b);
    test_rare_state(a, b);
    test_copy(a);
    test_refusal(a);
    test_backups(a);
    test_maps(a);
    test_gens(a);
    test_changed_content(a);
    test_damage(a);
    sim_destroy(a);
    sim_destroy(b);
    printf("save: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
