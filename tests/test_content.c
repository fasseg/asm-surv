/* The shipped content loads, is complete and can be played through. The parser and loader survive damaged files. */
#include "core/def.h"
#include "sim/content.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int failures;
#define CHECK(x, ...) do { if (!(x)) { failures++; printf("%s:%d: %s: ", __FILE__, __LINE__, #x); printf(" " __VA_ARGS__); putchar('\n'); } } while (0)

static const char *const files[] = { "materials.def", "models.def", "items.def", "research.def", "recipes.def", "pieces.def", "loot.def", "creatures.def", "nodes.def" };
static content c, copy;

static void print_line(const char *line) { printf("  %s\n", line); }

static char *read_file(const char *path, size_t *size) {
    FILE *const f = fopen(path, "rb");
    if (!f) die("%s: cannot open", path);
    char *const text = malloc(1 << 20);
    *size = fread(text, 1, 1 << 20, f);
    fclose(f);
    return text;
}

static void write_file(const char *path, const char *text, size_t size) {
    FILE *const f = fopen(path, "wb");
    if (!f || fwrite(text, 1, size, f) != size || fclose(f)) die("%s: cannot write", path);
}

/* --- parser --- */

static int parse(def_file *f, const char *text) { return def_parse(f, "t.def", text, strlen(text)); }

static void expect_error(const char *text, const char *error) {
    def_file f;
    CHECK(parse(&f, text) == -1, "%s", text);
    CHECK(!strncmp(f.error, error, strlen(error)), "got '%s', wanted '%s'", f.error, error);
    CHECK(f.block_count == 0);
    def_free(&f);
}

static void test_parser(void) {
    def_file f;
    CHECK(parse(&f, "# c\nitem a {\n  name \"A \\\"b\\\" # c\" # tail\n  n 1.5 -2\r\n  n 3\n  flag\n}\nitem b {}\nitem d { x 1 }") == 0, "%s", f.error);
    CHECK(f.block_count == 3);
    if (f.block_count == 3) {
        const def_block *const b = &f.blocks[0];
        CHECK(!strcmp(b->kind, "item") && !strcmp(b->id, "a") && b->line == 2 && b->key_count == 4);
        CHECK(!strcmp(def_str(b, "name", ""), "A \"b\" # c"));
        CHECK(def_num(b, "n", 0) == 1.5f && def_find(b, "n")->count == 2 && def_find(b, "n")->line == 4);
        CHECK(def_find(b, "flag")->count == 0 && !def_find(b, "none") && def_num(b, "none", 7) == 7 && def_num(b, "name", 7) == 7);
        CHECK(!strcmp(f.blocks[1].id, "b") && f.blocks[1].key_count == 0 && def_num(&f.blocks[2], "x", 0) == 1);
    }
    def_free(&f);
    CHECK(parse(&f, "") == 0 && f.block_count == 0);
    def_free(&f);
    CHECK(def_load(&f, "/nonexistent.def") == -1 && strstr(f.error, "/nonexistent.def"));
    def_free(&f);
    CHECK(def_load(&f, "/") == -1 && f.error[0]);
    def_free(&f);

    expect_error("item", "t.def:1: expected an id, found the end of the file");
    expect_error("item a\n{", "t.def:1: expected '{', found the end of the line");
    expect_error("\nitem a {\n name x\n", "t.def:2: 'a' has no closing '}'");
    expect_error("item a {\n name \"x\n}", "t.def:2: string without");
    expect_error("item a {\n name \"x\\n\"\n}", "t.def:2: only");
    expect_error("item a {\n b {\n}}", "t.def:2: expected a value, found '{'");
    expect_error("}", "t.def:1: expected a definition, found '}'");
    expect_error("item a {\n b \x01\n}", "t.def:2: unexpected byte 0x01");
    expect_error("item a {\n b 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17\n}", "t.def:2: 'b' has more than 16");
    CHECK(def_parse(&f, "t.def", "a b {\0}", 7) == -1);
    def_free(&f);

    float v;
    CHECK(def_num_ok("-1.5e2", &v) && v == -150);
    static const char *const bad[] = { "", " 1", "1 ", "nan", "inf", "0x10", "1e99", "1.2.3", "-", "abc", "1f" };
    for (size_t i = 0; i < COUNT(bad); i++) CHECK(!def_num_ok(bad[i], &v), "'%s'", bad[i]);
}

/* Damages text in one of several ways, returns the new size */
static size_t mutate(rng *r, char *text, size_t size, size_t room) {
    static const char odd[] = "{}\"#\\\n\0\xff 9-";
    for (u32 n = 1 + rng_below(r, 4); n--;) {
        const size_t at = rng_below(r, (u32)size + 1), len = 1 + rng_below(r, 40);
        switch (rng_below(r, 6)) {
        case 0: if (at < size) text[at] = (char)rng_u32(r); break;
        case 1: if (at < size) text[at] = odd[rng_below(r, sizeof odd - 1)]; break;
        case 2: if (!rng_below(r, 8)) size = at; break;
        case 3: if (at + len <= size) { memmove(text + at, text + at + len, size - at - len); size -= len; } break;
        case 4: if (size + len <= room) { memmove(text + at + len, text + at, size - at); size += len; } break; /* repeats a piece */
        case 5: if (at < size) text[at] ^= (char)(1u << rng_below(r, 8)); break;
        }
    }
    return size;
}

/* Reads everything a parse result points at, for the sanitizer */
static size_t walk(const def_file *f) {
    size_t n = 0;
    for (int b = 0; b < f->block_count; b++) {
        n += strlen(f->blocks[b].kind) + strlen(f->blocks[b].id);
        for (int k = 0; k < f->blocks[b].key_count; k++) {
            n += strlen(f->blocks[b].keys[k].name);
            for (int v = 0; v < f->blocks[b].keys[k].count; v++) n += strlen(f->blocks[b].keys[k].value[v]);
        }
    }
    return n;
}

static int has_line(const char *error) {
    const char *const at = strstr(error, ".def:");
    return at && at[5] >= '1' && at[5] <= '9';
}

static void test_damaged(void) {
    rng r = rng_seed(7);
    char dir[] = "/tmp/asm-surv-content-XXXXXX", path[COUNT(files)][64];
    char *text[COUNT(files)];
    size_t size[COUNT(files)];
    if (!mkdtemp(dir)) die("no temporary directory");
    for (size_t i = 0; i < COUNT(files); i++) {
        char from[64];
        snprintf(from, sizeof from, "common/data/%s", files[i]);
        snprintf(path[i], sizeof path[i], "%s/%s", dir, files[i]);
        text[i] = read_file(from, &size[i]);
        write_file(path[i], text[i], size[i]);
    }
    const size_t room = 1 << 17;
    char *const work = malloc(room);
    int refused = 0;
    for (int i = 0; i < 6000; i++) {
        const u32 k = rng_below(&r, COUNT(files));
        size_t n = size[k] < 3000 ? size[k] : 3000;
        memcpy(work, text[k] + rng_below(&r, (u32)(size[k] - n + 1)), n);
        n = mutate(&r, work, n, room);
        char *const tight = malloc(n ? n : 1);   /* an exact allocation, so reading past the end is caught */
        memcpy(tight, work, n);
        def_file f;
        if (def_parse(&f, "x.def", tight, n)) { refused++; CHECK(has_line(f.error), "%s", f.error); }
        walk(&f);
        def_free(&f);
        free(tight);
    }
    for (int i = 0; i < 3000; i++) {             /* pure noise */
        size_t n = rng_below(&r, 300);
        char *const noise = malloc(n ? n : 1);
        for (size_t b = 0; b < n; b++) noise[b] = i & 1 ? (char)rng_u32(&r) : "a1 {}\"#\\\n"[rng_below(&r, 9)];
        def_file f;
        def_parse(&f, "x.def", noise, n);
        walk(&f);
        def_free(&f);
        free(noise);
    }
    CHECK(refused > 1000, "%d", refused);

    int loaded = 0;
    for (int i = 0; i < 1200; i++) {
        const u32 k = rng_below(&r, COUNT(files));
        memcpy(work, text[k], size[k]);
        write_file(path[k], work, mutate(&r, work, size[k], room));
        if (content_load(&copy, dir)) CHECK(has_line(copy.error), "%s", copy.error);
        else if (++loaded % 25 == 0) content_validate(&copy, 0);
        write_file(path[k], text[k], size[k]);
    }
    CHECK(content_load(&copy, dir) == 0, "%s", copy.error);
    unlink(path[2]);
    CHECK(content_load(&copy, dir) == -1 && strstr(copy.error, "items.def"));

    /* Bad references and values name the place */
    static const struct { int file; const char *text, *error; } cases[] = {
        { 2, "item a {\n name A\n kind tool\n model nothing\n}", "items.def:4: model: unknown model 'nothing'" },
        { 2, "item a {\n name A\n kind tool\n colour 1 1 1\n}", "items.def:4: item has no key 'colour'" },
        { 2, "item a {\n name A\n kind toll\n}", "items.def:3: unknown kind 'toll'" },
        { 2, "item a {\n name A\n kind tool\n damage much\n}", "items.def:4: damage: 'much' is not a number" },
        { 2, "item a {\n name A\n kind tool\n stack 0\n}", "items.def:4: stack: 0 is outside" },
        { 2, "item a {\n name A\n kind tool\n name B\n}", "items.def:4: 'name' is given twice" },
        { 2, "item a {\n name A\n kind tool\n}\nitem a {\n}", "items.def:5: 'a' is defined twice" },
        { 2, "item a {\n name A\n kind wearable\n}", "items.def:1: item 'a': wear" },
        { 2, "tool a {\n}", "items.def:1: expected 'item', found 'tool'" },
        { 4, "recipe a {\n input any cheese 1\n}", "recipes.def:2: unknown material class 'cheese'" },
        { 4, "recipe a {\n input stick 1 softness 3\n}", "recipes.def:2: unknown property 'softness'" },
        { 4, "recipe a {\n input stick 1\n}", "recipes.def:1: recipe 'a' needs inputs and outputs" },
    };
    write_file(path[2], text[2], size[2]);
    for (size_t i = 0; i < COUNT(cases); i++) {
        const int k = cases[i].file;
        write_file(path[k], cases[i].text, strlen(cases[i].text));
        CHECK(content_load(&copy, dir) == -1 && strstr(copy.error, cases[i].error), "'%s', wanted '%s'", copy.error, cases[i].error);
        write_file(path[k], text[k], size[k]);
    }
    for (size_t i = 0; i < COUNT(files); i++) { unlink(path[i]); free(text[i]); }
    rmdir(dir);
    free(work);
}

/* --- the shipped content --- */

static void in_range(const char *what, int n, int lo, int hi) { CHECK(n >= lo && n <= hi, "%s: %d, wanted %d to %d", what, n, lo, hi); }

static void test_counts(void) {
    int kinds[ITEM_KIND_COUNT] = { 0 }, wear[WEAR_COUNT] = { 0 }, eras[ERA_COUNT] = { 0 }, shapes[SHAPE_COUNT][4] = { 0 }, devices[DEVICE_COUNT] = { 0 }, stations[STATION_COUNT] = { 0 };
    for (int i = 0; i < c.item_count; i++) {
        kinds[c.items[i].kind]++;
        if (c.items[i].wear != 0xff) wear[c.items[i].wear]++;
        CHECK(c.items[i].desc[0] && c.items[i].glyph[0] && c.items[i].stack_max, "%s", c.items[i].id);
    }
    for (int i = 0; i < c.research_count; i++) eras[c.research[i].era]++;
    for (int i = 0; i < c.piece_count; i++) {
        shapes[c.pieces[i].shape][c.pieces[i].tier]++;
        devices[c.pieces[i].device]++;
        stations[c.pieces[i].station]++;
        CHECK(c.pieces[i].desc[0], "%s", c.pieces[i].id);
    }
    in_range("materials", c.material_count, 18, 28);
    in_range("items", c.item_count, 200, 300);
    in_range("weapons", kinds[ITEM_WEAPON], 28, 36);
    in_range("wearables", kinds[ITEM_WEARABLE], 40, 52);
    in_range("blueprints", kinds[ITEM_BLUEPRINT], 6, 20);
    in_range("recipes", c.recipe_count, 180, 300);
    in_range("research", c.research_count, 85, 120);
    in_range("pieces", c.piece_count, 85, 110);
    in_range("creatures", c.creature_count, 10, 10);
    in_range("nodes", c.node_count, 33, 52);
    in_range("loot tables", c.loot_count, 14, 30);
    for (int i = 0; i < WEAR_COUNT; i++) in_range(wear_slot_names[i], wear[i], 4, 14);
    for (int i = 0; i < ERA_COUNT; i++) in_range(era_names[i], eras[i], 12, 30);
    for (int i = 0; i < SHAPE_PROP; i++) for (int t = 0; t < 4; t++) CHECK(shapes[i][t] == 1, "%s tier %d", shape_names[i], t);
    for (int i = 1; i < DEVICE_COUNT; i++) CHECK(devices[i], "no piece is a %s", device_names[i]);
    for (int i = 1; i < STATION_COUNT; i++) CHECK(stations[i], "no piece is a %s", station_names[i]);
}

static const recipe_def *recipe_of(const char *id) {
    const int i = content_find_recipe(&c, id);
    CHECK(i >= 0, "%s", id);
    return &c.recipes[i < 0 ? 0 : i];
}
static const item_def *item_of(const char *id) {
    const int i = content_find_item(&c, id);
    CHECK(i >= 0, "%s", id);
    return &c.items[i < 0 ? 0 : i];
}

static void test_balance(void) {
    static const char *const hands[] = { "stick", "stone", "flint", "fiber" }, *const first[] = { "hatchet_stone", "pickaxe_stone", "knife_stone", "club", "bandage", "torch" };
    for (size_t h = 0; h < COUNT(hands); h++) {
        const int item = content_find_item(&c, hands[h]);
        for (int b = 0; b < BIOME_COUNT; b++) {
            float found = 0;
            for (int i = 0; i < c.node_count; i++)
                for (int k = 0; c.nodes[i].pickup && k < 3; k++)
                    if (c.nodes[i].finish[k].count && c.nodes[i].finish[k].item == item) found += c.nodes[i].density[b];
            CHECK(found >= 0.5f, "%s: %.1f per hectare in biome %d", hands[h], (double)found, b);
        }
    }
    for (size_t i = 0; i < COUNT(first); i++) {
        const recipe_def *const r = recipe_of(first[i]);
        CHECK(r->station == STATION_HAND && r->research == NONE16 && r->seconds <= 10, "%s", first[i]);
    }
    /* Each climate part takes a later era */
    for (int i = 0; i < 5; i++) {
        char id[32];
        snprintf(id, sizeof id, "climate_part_%d", i + 1);
        const recipe_def *const r = recipe_of(id);
        CHECK(r->research != NONE16 && c.research[r->research].era == i, "%s", id);
    }
    CHECK(item_of("club")->stats.v[STAT_damage] == 14);
    CHECK(fabsf(item_of("rifle_auto")->stats.v[STAT_damage] + item_of("rifle_round")->stats.v[STAT_damage] - 45) < 5);
    CHECK(fabsf(item_of("plasma_rifle")->stats.v[STAT_damage] - 67) < 8);
    const int wolf = content_find_creature(&c, "wolf");
    CHECK(wolf >= 0 && c.creatures[wolf].hp == 60 && c.creatures[wolf].damage == 12);
    const int start = content_find_piece(&c, "research_table");
    CHECK(start >= 0 && c.pieces[start].research == NONE16);
}

/* The validator has to notice what it claims to */
static void expect_problem(const char *text) {
    const int n = content_validate(&copy, 0);
    CHECK(n > 0, "not noticed: %s", text);
    copy = c;
}

static void test_validator(void) {
    copy = c;
    const int fire = content_find_research(&c, "herbalism"), later = content_find_research(&c, "field_medicine");
    copy.research[fire].prereqs[copy.research[fire].prereq_count++] = (u16)later;
    expect_problem("research cycle");
    copy.items[content_find_item(&c, "rifle_auto")].ammo = NONE16;
    expect_problem("weapon without ammo");
    copy.pieces[content_find_piece(&c, "wall_wood")].upgrade_to = NONE16;
    expect_problem("missing upgrade");
    copy.items[0].model = NONE16;
    expect_problem("missing model");
    copy.pieces[content_find_piece(&c, "forge")].max_temperature = 1000;
    expect_problem("forge too cold");
    copy.pieces[content_find_piece(&c, "workbench_metal")].station_tier = 1;
    expect_problem("no bench of tier 2");
    copy.pieces[content_find_piece(&c, "research_console")].station_tier = 1;
    expect_problem("no research station of tier 3");
    copy.pieces[content_find_piece(&c, "generator")].power = 0;
    expect_problem("nothing makes power");
    copy.recipes[content_find_recipe(&c, "climate_part_5")].output_count = 0;
    expect_problem("item without a source");
    copy.nodes[content_find_node(&c, "ore_iron")].min_power = 9;
    expect_problem("ore too hard for any tool");
    copy.items[content_find_item(&c, "bp_smg")].teaches = (u16)fire;
    expect_problem("blueprint missing");
    for (int i = 0; i < copy.item_count; i++) copy.items[i].insight = 1;
    expect_problem("not enough insight");
    for (int i = 0; i < copy.node_count; i++) copy.nodes[i].density[2] *= 2;
    expect_problem("too many nodes");
}

int main(void) {
    test_parser();
    if (content_load(&c, "common/data")) { printf("%s\n", c.error); return 1; }
    printf("%d materials, %d models, %d items, %d recipes, %d research, %d pieces, %d creatures, %d nodes, %d loot tables\n", c.material_count, c.model_count,
           c.item_count, c.recipe_count, c.research_count, c.piece_count, c.creature_count, c.node_count, c.loot_count);
    const int problems = content_validate(&c, print_line);
    CHECK(problems == 0, "%d", problems);
    test_counts();
    test_balance();
    test_validator();
    test_damaged();
    printf(failures ? "%d checks failed\n" : "content ok\n", failures);
    return failures != 0;
}
