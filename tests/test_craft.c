#include "sim_fixture.h"

static const u16 any_slot[6] = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 };

static sim_cmd craft_cmd(int recipe, u32 n, u32 dev) {
    sim_cmd c = { .kind = CMD_CRAFT, .a = (u32)recipe, .n = n, .b = dev };
    memcpy(c.slots, any_slot, sizeof any_slot);
    return c;
}
static void run(sim *s, float seconds) { for (int i = 0; i < (int)(seconds * SIM_HZ) + 2; i++) { craft_tick(s); s->tick++; } }
static float stat(const item_stack *st, int k) { item_stats v; stack_stats(&g_c, st, &v); return v.v[k]; }

static void test_stats(void) {
    item_stack a = stack_make(&g_c, I_BLADE, 1, 50), b = a, w = a;
    a.material = M_IRON; b.material = M_STEEL; w.material = M_WOOD;
    CHECK(stat(&b, STAT_damage) > stat(&a, STAT_damage) && stat(&a, STAT_damage) > stat(&w, STAT_damage));
    CHECK(stat(&b, STAT_chop) > stat(&a, STAT_chop) && stat(&b, STAT_durability) > stat(&a, STAT_durability));
    CHECK(stat(&w, STAT_weight) < stat(&a, STAT_weight));
    item_stack low = a, high = a;
    low.quality = 0; high.quality = 100;
    CHECK(fabsf(stat(&high, STAT_damage) / stat(&low, STAT_damage) - 2) < 0.01f);
    CHECK(stat(&high, STAT_weight) == stat(&low, STAT_weight));

    item_stack axe = stack_make(&g_c, I_AXE, 1, 50);
    const float bare = stat(&axe, STAT_damage);
    axe.parts[0] = (part_ref){ I_BLADE, M_IRON, 50 };
    CHECK(fabsf(stat(&axe, STAT_damage) - bare - stat(&a, STAT_damage)) < 0.01f);
    item_stack spike = stack_make(&g_c, I_SPIKE, 1, 50);
    axe.parts[1] = (part_ref){ I_SPIKE, 0xff, 50 };
    CHECK(fabsf(stat(&axe, STAT_damage) - (bare + stat(&a, STAT_damage) + stat(&spike, STAT_damage)) * 1.5f) < 0.01f);
    CHECK(stack_make(&g_c, I_APPLE, 3, 50).durability == 1000);
}

static void test_queue(sim *s) {
    const char *why;
    clear_bag(s);
    CHECK(!recipe_can(s, 0, R_BLADE, NONE32, 0, &why) && !strcmp(why, "Missing ingredients"));
    player_give(s, 0, stack_make(&g_c, I_STEEL, 10, 50));
    player_give(s, 0, stack_make(&g_c, I_IRON, 5, 50));
    item_stack p;
    CHECK(recipe_preview(s, 0, R_BLADE, any_slot, NONE32, 0, &p) && p.material == M_IRON); /* the cheaper metal */
    u16 wish[6] = { 0, NONE16, NONE16, NONE16, NONE16, NONE16 };
    CHECK(recipe_preview(s, 0, R_BLADE, wish, NONE32, 0, &p) && p.material == M_STEEL);

    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT, .a = R_BLADE, .n = 2, .b = NONE32, .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } });
    CHECK(have(s, I_IRON) == 1 && s->players[0].craft[0].count == 2);
    run(s, 1);
    CHECK(have(s, I_BLADE) == 1);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = NONE32 });
    CHECK(have(s, I_IRON) == 3 && s->players[0].craft[0].count == 0);
    CHECK(recipe_most(s, 0, R_BLADE, any_slot, NONE32, 0, 50) == 5 && recipe_most(s, 0, R_BLADE, any_slot, NONE32, 0, 3) == 3);
    /* More than there is material for: as many as possible */
    sim_cmd many = craft_cmd(R_BLADE, 50, NONE32);
    craft_command(s, 0, &many);
    CHECK(s->players[0].craft[0].count == 5 && have(s, I_STEEL) == 0);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = NONE32 });
    CHECK(have(s, I_STEEL) == 10);

    /* The exact iron must not be used up by the "any metal" ingredient, and the hard one needs steel */
    clear_bag(s);
    player_give(s, 0, stack_make(&g_c, I_IRON, 1, 50));
    player_give(s, 0, stack_make(&g_c, I_STEEL, 1, 50));
    CHECK(!recipe_can(s, 0, R_GREEDY, NONE32, 0, &why) && recipe_most(s, 0, R_GREEDY, any_slot, NONE32, 0, 50) == 0);
    player_give(s, 0, stack_make(&g_c, I_STEEL, 1, 50));
    CHECK(recipe_can(s, 0, R_GREEDY, NONE32, 0, &why));
    clear_bag(s);
    player_give(s, 0, stack_make(&g_c, I_IRON, 9, 50));
    CHECK(!recipe_can(s, 0, R_GREEDY, NONE32, 0, &why) && !strcmp(why, "A better material is needed"));
}

static void test_station(sim *s) {
    const vec3 at = v3_add(s->players[0].body.pos, v3(1.5f, 0, 0));
    const u32 bench = fixture_place(s, P_BENCH, at), forge = fixture_place(s, P_FORGE, at);
    const char *why;
    clear_bag(s);
    item_stack blade = stack_make(&g_c, I_BLADE, 1, 80), haft = stack_make(&g_c, I_HAFT, 1, 40);
    blade.material = M_STEEL; haft.material = M_WOOD;
    player_give(s, 0, blade); player_give(s, 0, haft);
    CHECK(!recipe_can(s, 0, R_AXE, NONE32, 0, &why) && !strcmp(why, "Needs a workbench"));
    CHECK(!recipe_can(s, 0, R_AXE, forge, 0, &why));
    CHECK(recipe_can(s, 0, R_AXE, bench, 0, &why));
    sim_cmd axe_cmd = craft_cmd(R_AXE, 1, bench);
    craft_command(s, 0, &axe_cmd);
    run(s, 1.1f);
    container *out = &s->containers[s->devices[bench].container];
    CHECK(out->slot[0].item == I_AXE && out->slot[0].material == M_STEEL && out->slot[0].parts[0].item == I_BLADE && out->slot[0].parts[0].quality == 80 && out->slot[0].parts[1].material == M_WOOD);

    /* Parts come off and go on, whole */
    s->players[0].bag[0] = out->slot[0]; out->slot[0] = EMPTY_STACK;
    item_stack *axe = &s->players[0].bag[0];
    items_command(s, 0, &(sim_cmd){ .kind = CMD_DETACH_PART, .a = 0, .b = 0 });
    CHECK(axe->parts[0].item == I_BLADE); /* required */
    s->players[0].bag[1] = stack_make(&g_c, I_SPIKE, 2, 60);
    const float before = stat(axe, STAT_damage);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_ATTACH_PART, .a = 0, .b = 1 });
    CHECK(stat(axe, STAT_damage) > before && s->players[0].bag[1].count == 1);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_DETACH_PART, .a = 0, .b = 2 });
    CHECK(stat(axe, STAT_damage) == before && have(s, I_SPIKE) == 2);

    /* Repair wants its material and costs a little quality */
    const int max = (int)stat(axe, STAT_durability);
    const u8 quality = axe->quality;
    axe->durability = (u16)(max / 3);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR, .a = 0 });
    CHECK(axe->durability == max / 3);
    player_give(s, 0, stack_make(&g_c, I_STEEL, 5, 50));
    items_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR, .a = 0 });
    CHECK(have(s, I_STEEL) < 5 && axe->quality < quality && axe->durability == (int)stat(axe, STAT_durability) && axe->durability <= max);
    const u32 insight = s->players[0].insight;
    items_command(s, 0, &(sim_cmd){ .kind = CMD_DISMANTLE, .a = 0 });
    CHECK(s->players[0].insight == insight + 7 && s->players[0].studied[I_AXE] && have(s, I_AXE) == 0 && have(s, I_BLADE) == 1 && have(s, I_HAFT) == 1 && have(s, I_IRON) == 2);

    /* Heat */
    s->players[0].known[1] = 1;
    sim_cmd smelt = craft_cmd(R_SMELT, 1, forge);
    clear_bag(s);
    player_give(s, 0, stack_make(&g_c, I_IRON, 4, 50));
    craft_command(s, 0, &smelt);
    run(s, 3);
    CHECK(s->devices[forge].queue[0].count == 1 && s->devices[forge].progress == 0);
    s->devices[forge].temperature = 1000;
    run(s, 2.1f);
    CHECK(s->devices[forge].queue[0].count == 0 && s->containers[s->devices[forge].container].slot[0].item == I_STEEL);
    /* Turned off, or without fuel, it makes nothing however hot it still is */
    player_give(s, 0, stack_make(&g_c, I_IRON, 4, 50));
    craft_command(s, 0, &smelt);
    device *const hot = &s->devices[forge];
    hot->temperature = 1000;
    s->pieces[hot->piece].on = 0;
    run(s, 5);
    CHECK(hot->queue[0].count == 1 && hot->progress == 0);
    s->pieces[hot->piece].on = 1; hot->starved = 1;
    run(s, 5);
    CHECK(hot->queue[0].count == 1 && hot->progress == 0);
    hot->starved = 0;
    run(s, 2.1f);
    CHECK(hot->queue[0].count == 0);

    /* What hands make a workbench makes too: in its own queue, from what lies in it, and there it stays. A forge does not */
    container *const top = &s->containers[s->devices[bench].container];
    clear_bag(s);
    for (int i = 0; i < top->slots; i++) top->slot[i] = EMPTY_STACK;
    top->slot[0] = stack_make(&g_c, I_IRON, 2, 50);
    CHECK(recipe_place(s, R_BLADE, bench) == bench && recipe_place(s, R_BLADE, forge) == NONE32 && recipe_place(s, R_BLADE, NONE32) == NONE32 && recipe_place(s, R_SMELT, forge) == forge);
    CHECK(recipe_can(s, 0, R_BLADE, bench, 0, &why) && !recipe_can(s, 0, R_BLADE, NONE32, 0, &why));
    sim_cmd blade_cmd = craft_cmd(R_BLADE, 1, bench);
    craft_command(s, 0, &blade_cmd);
    CHECK(s->devices[bench].queue[0].count == 1 && !s->players[0].craft[0].count && stack_empty(&top->slot[0]));
    run(s, 1.1f);
    CHECK(top->slot[0].item == I_BLADE && !have(s, I_BLADE) && !s->devices[bench].queue[0].count);
    player_give(s, 0, stack_make(&g_c, I_IRON, 2, 50));
    blade_cmd.b = forge;
    craft_command(s, 0, &blade_cmd);
    CHECK(s->players[0].craft[0].count == 1 && !s->devices[forge].queue[0].count);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = NONE32 });

    /* What lies in the station counts for it, and goes first. For the hands and other stations it does not */
    container *const in = &s->containers[s->devices[forge].container];
    clear_bag(s);
    in->slot[0] = EMPTY_STACK;
    in->slot[1] = stack_make(&g_c, I_IRON, 4, 50);
    CHECK(recipe_can(s, 0, R_SMELT, forge, 0, &why));
    CHECK(!recipe_can(s, 0, R_BLADE, NONE32, 0, &why) && !recipe_can(s, 0, R_BLADE, forge, 0, &why));
    const ingredient *const iron = &g_c.recipes[R_SMELT].inputs[0];
    CHECK(ingredient_have(s, 0, R_SMELT, iron, forge, 0) == 4 && ingredient_have(s, 0, R_SMELT, iron, bench, 0) == 0 && ingredient_have(s, 0, R_BLADE, iron, forge, 0) == 0);
    player_give(s, 0, stack_make(&g_c, I_IRON, 7, 50));
    craft_command(s, 0, &smelt);
    CHECK(s->devices[forge].queue[0].count == 1 && in->slot[1].count == 4 - iron->count && have(s, I_IRON) == 7);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = forge });
    CHECK(have(s, I_IRON) + in->slot[1].count == 11);
    /* The wood under the fire goes last, or the work puts out its own fire */
    in->slot[1] = stack_make(&g_c, I_IRON, 4, 50);
    clear_bag(s);
    player_give(s, 0, stack_make(&g_c, I_IRON, 7, 50));
    g_c.items[I_IRON].fuel = 60;
    craft_command(s, 0, &smelt);
    CHECK(s->devices[forge].queue[0].count == 1 && in->slot[1].count == 4 && have(s, I_IRON) == 7 - iron->count);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = forge });
    clear_bag(s);
    CHECK(recipe_can(s, 0, R_SMELT, forge, 0, &why));
    g_c.items[I_IRON].fuel = 0;
    in->slot[1] = EMPTY_STACK;

    s->players[0].known[1] = 0;
    CHECK(!recipe_can(s, 0, R_SMELT, forge, 0, &why) && !strcmp(why, "Not researched yet"));
}

static void test_research(sim *s) {
    const char *why;
    memset(s->players[0].known, 0, sizeof s->players[0].known);
    clear_bag(s);
    s->players[0].insight = 5;
    s->players[0].open_device = NONE32;
    CHECK(!research_can(s, 0, 0, &why) && !strcmp(why, "Not enough insight"));
    s->players[0].bag[0] = stack_make(&g_c, I_RELIC, 1, 50);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_DISMANTLE, .a = 0 });
    CHECK(s->players[0].insight == 30 && have(s, I_RELIC) == 0);
    CHECK(!research_can(s, 0, 1, &why) && !strcmp(why, "Something else has to be researched first"));
    research_command(s, 0, &(sim_cmd){ .kind = CMD_RESEARCH, .a = 0 });
    CHECK(s->players[0].known[0] == 1 && s->players[0].insight == 20);
    CHECK(!research_can(s, 0, 1, &why) && !strcmp(why, "Needs a research station"));
    s->players[0].open_device = fixture_place(s, P_STUDY, s->players[0].body.pos);
    CHECK(research_can(s, 0, 1, &why));
    CHECK(!research_can(s, 0, 3, &why) && !strcmp(why, "Needs a better research station"));
    CHECK(!research_can(s, 0, 2, &why) && !strcmp(why, "Needs a blueprint"));
    s->players[0].bag[0] = stack_make(&g_c, I_PRINT, 1, 50);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_USE_ITEM, .a = 0 });
    s->players[0].insight = 0;
    CHECK(s->players[0].known[2] == 2 && have(s, I_PRINT) == 0 && research_can(s, 0, 2, &why));
    research_command(s, 0, &(sim_cmd){ .kind = CMD_RESEARCH, .a = 2 });
    CHECK(s->players[0].known[2] == 1);
    s->players[0].open_device = NONE32;
}

/* --- straight from the chests --- */

static container *chest_at(sim *s, float x) { return &s->containers[s->devices[fixture_place(s, P_CHEST, v3_add(s->players[0].body.pos, v3(x, 0, 0)))].container]; }
static int in(const container *k, int item) { return slots_count(k->slot, k->slots, item); }

static void test_chests(void) {
    sim *s = fixture_sim(3);
    const char *why;
    const ingredient *const metal = &g_c.recipes[R_BLADE].inputs[0];
    /* Set down in another order than by distance. The last two are out of reach and no chest */
    container *const far = chest_at(s, -39), *const near = chest_at(s, 3), *const mid = chest_at(s, 12), *const out = chest_at(s, 41);
    const u32 forge = fixture_place(s, P_FORGE, v3_add(s->players[0].body.pos, v3(0, 0, 2)));
    container *const hot = &s->containers[s->devices[forge].container];
    clear_bag(s);
    out->slot[0] = stack_make(&g_c, I_IRON, 50, 50);
    hot->slot[0] = stack_make(&g_c, I_IRON, 50, 50);
    u16 at[STOCK_CHESTS];
    CHECK(stock_chests(s, 0, s->players[0].body.pos, at) == 3 && &s->containers[at[0]] == near && &s->containers[at[1]] == mid && &s->containers[at[2]] == far);
    CHECK(!recipe_can(s, 0, R_BLADE, NONE32, 0, &why) && !strcmp(why, "Missing ingredients"));

    /* None of the three places has enough for one, together they have */
    s->players[0].bag[5] = stack_make(&g_c, I_IRON, 1, 90);
    near->slot[7] = stack_make(&g_c, I_IRON, 1, 30);
    far->slot[0] = stack_make(&g_c, I_IRON, 2, 60); far->slot[1] = stack_make(&g_c, I_LOG, 50, 50);
    stock_list k;
    stock_open(s, 0, &k);
    CHECK(k.chests == 3 && k.kinds == 2 && ingredient_stored(&g_c, metal, &k) == 3 && ingredient_have(s, 0, R_BLADE, metal, NONE32, &k) == 4 && ingredient_have(s, 0, R_BLADE, metal, NONE32, 0) == 4);
    CHECK(recipe_most(s, 0, R_BLADE, any_slot, NONE32, 0, 50) == 2);
    item_stack made;
    CHECK(recipe_preview(s, 0, R_BLADE, any_slot, NONE32, 0, &made));
    sim_cmd blade = craft_cmd(R_BLADE, 1, NONE32);
    craft_command(s, 0, &blade);
    CHECK(s->players[0].craft[0].count == 1 && s->players[0].craft[0].inputs[0].count == 2 && s->players[0].craft[0].inputs[0].quality == 60);      /* the bag, then the nearest */
    CHECK(!have(s, I_IRON) && !in(near, I_IRON) && in(far, I_IRON) == 2);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = NONE32 });
    CHECK(have(s, I_IRON) == 2 && !in(near, I_IRON));                                                             /* given back to the bag */

    /* What one asks for: the steel in the chest, though there is iron in the bag. As it is told, so it comes */
    mid->slot[0] = stack_make(&g_c, I_STEEL, 3, 40); far->slot[2] = stack_make(&g_c, I_STEEL, 5, 80);
    blade.slots[0] = stock_wish(&mid->slot[0]);
    CHECK(recipe_preview(s, 0, R_BLADE, blade.slots, NONE32, 0, &made) && made.material == M_STEEL && recipe_preview(s, 0, R_BLADE, any_slot, NONE32, 0, &made) && made.material == M_IRON);
    blade.n = 2;
    craft_command(s, 0, &blade);
    CHECK(s->players[0].craft[0].inputs[0].item == I_STEEL && s->players[0].craft[0].inputs[0].quality == 50 && !in(mid, I_STEEL) && in(far, I_STEEL) == 4 && have(s, I_IRON) == 2);
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = NONE32 });
    clear_bag(s);
    /* Two ingredients that draw on the same kind: each gets its own share of the better and the worse */
    far->slot[0] = EMPTY_STACK; far->slot[2] = EMPTY_STACK;
    near->slot[0] = stack_make(&g_c, I_STEEL, 1, 20); mid->slot[0] = stack_make(&g_c, I_STEEL, 1, 80); mid->slot[1] = stack_make(&g_c, I_IRON, 1, 50);
    sim_cmd greedy = craft_cmd(R_GREEDY, 9, NONE32);
    craft_command(s, 0, &greedy);
    CHECK(s->players[0].craft[0].count == 1 && s->players[0].craft[0].inputs[0].quality == 20 && s->players[0].craft[0].inputs[1].quality == 80 && s->players[0].craft[0].inputs[2].item == I_IRON);
    CHECK(!in(near, I_STEEL) && !in(mid, I_STEEL) && !in(mid, I_IRON));
    craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = NONE32 });

    /* At a station: what lies ready in it, the bag, the chests, and what it burns last of all */
    s->players[0].known[1] = 1;
    sim_cmd smelt = craft_cmd(R_SMELT, 1, forge);
    clear_bag(s);
    hot->slot[0] = stack_make(&g_c, I_IRON, 4, 50);
    near->slot[0] = stack_make(&g_c, I_IRON, 2, 50);
    g_c.items[I_IRON].fuel = 60;
    craft_command(s, 0, &smelt);
    CHECK(!in(near, I_IRON) && in(hot, I_IRON) == 4 && s->devices[forge].queue[0].count == 1);
    craft_command(s, 0, &smelt);
    CHECK(in(hot, I_IRON) == 2 && s->devices[forge].queue[1].count == 1);
    g_c.items[I_IRON].fuel = 0;
    near->slot[0] = stack_make(&g_c, I_IRON, 2, 50);
    craft_command(s, 0, &smelt);
    CHECK(in(near, I_IRON) == 2 && !in(hot, I_IRON));
    for (int i = 0; i < 3; i++) craft_command(s, 0, &(sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = forge });
    clear_bag(s);

    /* It is where the player stands that counts */
    s->players[0].body.pos.x += 5;
    CHECK(stock_chests(s, 0, s->players[0].body.pos, at) == 3 && &s->containers[at[0]] == near && &s->containers[at[1]] == mid && &s->containers[at[2]] == out);
    s->players[0].body.pos.x -= 5;

    /* Mending: from the chest, also what lies in one itself, and never with itself */
    near->slot[0] = near->slot[7] = EMPTY_STACK;
    near->slot[3] = stack_make(&g_c, I_AXE, 1, 50); near->slot[3].material = M_STEEL; near->slot[3].durability = 10;
    s->players[0].open_container = (u32)(near - s->containers);
    s->event_count = 0;
    items_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR, .a = 203 });
    CHECK(near->slot[3].durability == 10 && !strncmp(s->events[0].text, "Repairing needs ", 16) && !strstr(s->events[0].text, "missing"));
    mid->slot[4] = stack_make(&g_c, I_STEEL, 1, 50);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR, .a = 203 });
    CHECK(near->slot[3].durability == 10 && in(mid, I_STEEL) == 1 && strstr(s->events[1].text, " missing"));
    far->slot[4] = stack_make(&g_c, I_STEEL, 9, 50);
    items_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR, .a = 203 });
    CHECK(near->slot[3].item == I_AXE && near->slot[3].durability > 10 && !in(mid, I_STEEL) && in(far, I_STEEL) < 9);

    /* More chests than count: the nearest 32. More kinds than are told apart: the same ones for asking and for taking */
    for (int i = 0; i < 40; i++) chest_at(s, 13 + 0.5f * (float)i)->slot[0] = stack_make(&g_c, I_LOG, 1, 50);
    CHECK(stock_chests(s, 0, s->players[0].body.pos, at) == STOCK_CHESTS && &s->containers[at[0]] == near && &s->containers[at[1]] == mid);
    clear_bag(s);
    CHECK(recipe_most(s, 0, R_HAFT, any_slot, NONE32, 0, 99) == 30);
    for (int i = 0; i < STOCK_CHESTS; i++) for (int q = 0; q < 16; q++) { s->containers[at[i]].slot[q] = stack_make(&g_c, I_LOG, 1, 50); s->containers[at[i]].slot[q].charge = (u16)(i * 16 + q); }
    stock_open(s, 0, &k);
    CHECK(k.kinds == STOCK_KINDS && stock_count(&k, I_LOG) == STOCK_KINDS);
    sim_destroy(s);
}

/* --- nothing is ever lost or doubled --- */

static void tally(const item_stack *st, long total[I_ITEMS]) {
    if (stack_empty(st)) return;
    total[st->item] += st->count;
    for (int p = 0; p < STACK_PARTS; p++) if (st->parts[p].item != NONE16) total[st->parts[p].item] += st->count;
}

/* In metal, wood, spikes and so on, whatever it has been made into */
static void matter(const sim *s, long out[5]) {
    long n[I_ITEMS] = { 0 };
    for (int i = 0; i < BAG_SLOTS; i++) tally(&s->players[0].bag[i], n);
    for (int i = 0; i < WEAR_COUNT; i++) tally(&s->players[0].worn[i], n);
    for (int q = 0; q < QUEUE_LEN; q++) for (int i = 0; i < 6; i++) tally(&s->players[0].craft[q].inputs[i], n);
    for (int d = 0; d < s->device_top; d++) for (int q = 0; q < QUEUE_LEN; q++) for (int i = 0; i < 6; i++) tally(&s->devices[d].queue[q].inputs[i], n);
    for (int c = s->layout->loot_count; c < s->container_top; c++) if (s->containers[c].used) for (int i = 0; i < s->containers[c].slots; i++) tally(&s->containers[c].slot[i], n);
    for (int d = 0; d < MAX_DROPS; d++) if (s->drops[d].used) tally(&s->drops[d].stack, n);
    out[0] = n[I_IRON] + n[I_STEEL] + 2 * n[I_BLADE];
    out[1] = n[I_LOG] + n[I_HAFT];
    out[2] = n[I_SPIKE];
    out[3] = n[I_APPLE];
    out[4] = n[I_COAT] + n[I_MASK];
}

static void test_conservation(u64 seed) {
    sim *s = fixture_sim(seed);
    rng r = rng_seed(seed);
    const u32 bench = fixture_place(s, P_BENCH, v3_add(s->players[0].body.pos, v3(1.5f, 0, 0)));
    chest_at(s, 6); chest_at(s, -20);          /* one of the three is open at a time, all count for what is made */
    const u16 boxes[3] = { s->devices[bench].container, (u16)(s->container_top - 2), (u16)(s->container_top - 1) };
    s->players[0].open_container = boxes[0];
    static const u16 kinds[] = { I_IRON, I_STEEL, I_LOG, I_BLADE, I_HAFT, I_SPIKE, I_AXE, I_APPLE, I_COAT, I_MASK };
    clear_bag(s);
    for (int i = 0; i < 34; i++) {
        const int item = kinds[rng_below(&r, COUNT(kinds))];
        player_give(s, 0, stack_make(&g_c, item, 1 + (int)rng_below(&r, g_c.items[item].stack_max), (int)rng_below(&r, 101)));
    }
    long first[5], now[5];
    matter(s, first);
    for (int step = 0; step < 6000 && !g_failed; step++) {
        const u32 spots[3] = { rng_below(&r, BAG_SLOTS), 100 + rng_below(&r, WEAR_COUNT + 1), 200 + rng_below(&r, 9) };
        const u32 a = spots[rng_below(&r, 5) * 3 / 5], b = spots[rng_below(&r, 5) * 3 / 5], n = rng_below(&r, 4) ? 0 : 1 + rng_below(&r, 30);
        sim_cmd c = { .a = a, .b = b, .n = n };
        s->event_count = 0;
        if (step % 7 == 0) s->players[0].open_container = boxes[rng_below(&r, 3)];
        switch (rng_below(&r, 11)) {
        case 0: case 1: case 2: c.kind = CMD_MOVE_STACK; break;
        case 3: c.kind = CMD_QUICK_MOVE; break;
        case 4: c.kind = CMD_SORT_BAG; break;
        case 5: c.kind = CMD_DROP_STACK; break;
        case 6: c.kind = CMD_ATTACH_PART; break;
        case 7: c.kind = CMD_DETACH_PART; c.b = rng_below(&r, 6); break;
        case 8: { const int recipe = (int)rng_below(&r, 3); c = craft_cmd(recipe, 1 + rng_below(&r, 5), recipe == R_AXE ? bench : NONE32);
                  const item_stack like = stack_make(&g_c, kinds[rng_below(&r, 5)], 1, 50);
                  if (rng_below(&r, 2)) c.slots[rng_below(&r, 2)] = rng_below(&r, 2) ? stock_wish(&like) : (u16)rng_below(&r, BAG_SLOTS);
                  break; }
        case 9: c.kind = CMD_CRAFT_CANCEL; c.a = rng_below(&r, QUEUE_LEN); c.b = rng_below(&r, 2) ? bench : NONE32; break;
        default: /* pick a drop up again */
            for (u32 i = 0; i < MAX_DROPS; i++) if (s->drops[i].used) { s->players[0].target = (sim_target){ .kind = BODY_DROP, .index = i }; break; }
            c.kind = CMD_INTERACT;
        }
        if (c.kind == CMD_INTERACT) player_command(s, 0, &c);
        else if (c.kind == CMD_CRAFT || c.kind == CMD_CRAFT_CANCEL) craft_command(s, 0, &c);
        else items_command(s, 0, &c);
        for (int i = 0; i < 20; i++) craft_tick(s);
        s->tick++; /* drops fly, nothing spoils on these ticks */
        if (s->tick % 600 == 0) s->tick++;
        items_tick(s);
        matter(s, now);
        if (memcmp(first, now, sizeof now)) {
            printf("seed %llu step %d command %d (%u %u %u): %ld %ld %ld %ld %ld -> %ld %ld %ld %ld %ld\n", (unsigned long long)seed, step, c.kind, c.a, c.b, c.n,
                   first[0], first[1], first[2], first[3], first[4], now[0], now[1], now[2], now[3], now[4]);
            g_failed++;
        }
        for (int i = 0; i < BAG_SLOTS; i++) CHECK(stack_empty(&s->players[0].bag[i]) || s->players[0].bag[i].count <= g_c.items[s->players[0].bag[i].item].stack_max);
        for (int i = 0; i < WEAR_COUNT; i++) CHECK(stack_empty(&s->players[0].worn[i]) || (g_c.items[s->players[0].worn[i].item].wear == i && s->players[0].worn[i].count == 1));
    }
    /* Death puts everything into corpses, queue included */
    player_drop_corpse(s, 0);
    matter(s, now);
    CHECK(!memcmp(first, now, sizeof now));
    for (int i = 0; i < BAG_SLOTS; i++) CHECK(stack_empty(&s->players[0].bag[i]));
    sim_destroy(s);
}

int main(void) {
    fixture_content();
    test_stats();
    sim *s = fixture_sim(1);
    test_queue(s);
    test_station(s);
    test_research(s);
    sim_destroy(s);
    test_chests();
    for (u64 seed = 1; seed <= 6; seed++) test_conservation(seed);
    printf("craft: %s\n", g_failed ? "FAILED" : "ok");
    return g_failed != 0;
}
