/* What is cut, mined or built over is gone for everybody: for those who watch, for who comes later and after loading.
 * Under a piece nothing grows back. Through a server and two clients. */
#include "online_fixture.h"

static online O;
static sim *S;
static int A, B; static u32 pa, pb;

/* As the server and both clients have it: 1 gone, 0 standing, -1 they do not agree */
static int gone(u32 node) {
    const int n = S->nodes[node].gone;
    return O.world[A]->nodes[node].gone == n && O.world[B]->nodes[node].gone == n ? n : -1;
}
static u32 lone_node(int type) {
    const world_layout *const w = S->layout;
    for (int i = 0; i < w->node_count; i++) {
        if (w->nodes[i].type != type || S->nodes[i].gone || fabsf(w->nodes[i].pos.x) > 900 || fabsf(w->nodes[i].pos.z) > 900) continue;
        int alone = 1;
        for (int k = 0; k < w->node_count && alone; k++) alone = k == i || hypotf(w->nodes[k].pos.x - w->nodes[i].pos.x, w->nodes[k].pos.z - w->nodes[i].pos.z) > 6;
        for (int k = 0; k < w->prop_count && alone; k++) alone = hypotf(w->props[k].pos.x - w->nodes[i].pos.x, w->props[k].pos.z - w->nodes[i].pos.z) > 25;
        for (int k = 0; k < w->poi_count && alone; k++) alone = hypotf(w->pois[k].pos.x - w->nodes[i].pos.x, w->pois[k].pos.z - w->nodes[i].pos.z) > w->pois[k].radius + 25;
        if (alone) return (u32)i;
    }
    CHECK(0, "no %s stands alone", C.nodes[type].id);
    return NONE32;
}
static void both_to(vec3 at, float away) {
    put_player(S, pa, at.x, at.z + away); put_player(S, pb, at.x + 3, at.z + away);
    online_run(&O, 90);
}
/* Walked into, then worked with the best hand tool of that kind, blow by blow, as one does it: it stands in the way, and
 * when it is down both know */
static u32 work(int type, int stat) {
    const u32 n = lone_node(type);
    if (n == NONE32) return n;
    int tool = -1;
    for (int i = 0; i < C.item_count; i++) if (C.items[i].stats.v[stat] > (tool < 0 ? 0 : C.items[tool].stats.v[stat]) && C.items[i].stats.v[STAT_energy_use] <= 0) tool = i;
    const vec3 at = S->layout->nodes[n].pos;
    const char *const id = C.nodes[type].id;
    both_to(at, 3);
    CHECK(gone(n) == 0, "%s stands", id);
    player *const p = &S->players[pa];
    p->hotbar = 0; p->bag[0] = stack_make(&C, tool, 1, 100);
    O.in[A] = (sim_input){ .move_z = -1 };                  /* he looks along -z, at it: stopped, or around a thin stem, never through */
    float nearest = 9;
    for (int i = 0; i < 3 * SIM_HZ; i++) { online_step(&O); nearest = minf(nearest, hypotf(p->body.pos.x - at.x, p->body.pos.z - at.z)); }
    CHECK(nearest > 0.3f && nearest < 2.8f, "%s: walking at it from 3 m away he came within %.2f m of its middle", id, (double)nearest);
    O.in[A] = (sim_input){ 0 };
    both_to(at, maxf(1.6f * S->layout->nodes[n].scale, 1.1f));
    const vec3 to = v3_sub(v3_add(at, v3(0, 0.4f, 0)), player_eye(S, pa));
    O.in[A] = (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, hypotf(to.x, to.z)), .attack = 1 };
    int seen[2] = { 0, 0 }, t = 0;
    const float full = S->nodes[n].hp;
    for (; t < 90 * SIM_HZ && !(seen[0] && seen[1]); t++) {
        if (S->nodes[n].hp > full * 0.3f && S->nodes[n].hp < full * 0.9f && full > 12) S->nodes[n].hp = full * 0.3f;       /* the middle is like the rest */
        online_step(&O);
        for (int v = 0; v < 2; v++) for (int k = 0; k < O.world[v ? B : A]->event_count; k++) {
            const sim_event *const e = &O.world[v ? B : A]->events[k];
            seen[v] += e->kind == EV_NODE_GONE && e->index == n;
        }
    }
    O.in[A] = (sim_input){ 0 };
    online_run(&O, 60);
    CHECK(seen[0] == 1 && seen[1] == 1 && gone(n) == 1, "%s worked with %s for %.0f s: news %d and %d, gone %d (%.1f left), told %s", id, C.items[tool].id, (double)t / SIM_HZ, seen[0], seen[1], gone(n), (double)S->nodes[n].hp, told(S, pa));
    return n;
}
static u32 put(const char *id, vec3 pos) {
    sim_cmd c = { .kind = CMD_BUILD, .who = (u8)pa, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .slots = NO_SLOTS };
    static sim_input in[MAX_PLAYERS];
    sim_tick(S, in, MAX_PLAYERS, &c, 1);
    u32 index = NONE32;
    CHECK(saw(S, EV_PIECE_PLACED, pa, &index), "%s: %s", id, told(S, pa));
    online_run(&O, 60);
    return index;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    int soft[MAX_NODE_DEFS], softs = 0, mined[MAX_NODE_DEFS], mines = 0;
    for (int i = 0; i < C.node_count; i++) {               /* the flat world is a forest: everything may grow there */
        node_def *const d = &C.nodes[i];
        const int plant = d->pickup || !C.models[d->model].box_count;
        if (plant) soft[softs++] = i; else if (d->tool == TOOL_MINE) mined[mines++] = i;
        d->density[BIOME_FOREST] = plant ? 0.5f : d->tool == TOOL_MINE ? 0.2f : 0.1f;
        d->min_height = -100; d->max_height = 1000; d->grounds = ~0u;
    }
    CHECK(softs >= 14 && mines >= 10, "%d plants, %d to mine", softs, mines);

    const net_link wire = { .delay_ms = 40, .jitter_ms = 10, .loss = 0.02f };
    online_start(&O, world_flat(ON_SEED), &wire, (server_config){ 0 });
    S = server_sim(O.sv);
    A = online_join(&O, 1, "Ada"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); return 1; }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    S->cheats.no_ai = S->cheats.no_weather = 1;
    S->players[pa].cheats.god = S->players[pb].cheats.god = S->players[pa].cheats.build_free = 1;

    /* Mined with a pick in the hand, blow by blow, as one does it */
    u32 dug[MAX_NODE_DEFS], felled[DECOR_COUNT], covered[MAX_NODE_DEFS], floor_[MAX_NODE_DEFS];
    for (int m = 0; m < mines; m++) dug[m] = work(mined[m], STAT_mine);
    /* The trees of the woods, every kind: an axe fells them, a stump stays, the wood is his or lies there */
    const int logs = content_find_item(&C, "log");
    for (int k = 0; k < DECOR_COUNT; k++) {
        felled[k] = NONE32;
        if (!decor_trees[k].node) continue;
        const int type = content_find_node(&C, decor_trees[k].node);
        if (type < 0) { CHECK(0, "no node %s", decor_trees[k].node); continue; }
        player *const p = &S->players[pa];
        for (int i = 1; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
        const u32 n = felled[k] = work(type, STAT_chop);
        if (n == NONE32) continue;
        const phys_body *const stump = phys_get(S->phys, S->nodes[n].body);
        CHECK(stump && stump->box_count && stump->boxes == &C.boxes[C.models[C.nodes[type].stump_model].box_first], "%s leaves no stump", C.nodes[type].id);
        int got = 0, lying = 0;
        for (int i = 0; i < BAG_SLOTS; i++) got += p->bag[i].item == (u16)logs ? p->bag[i].count : 0;
        for (int i = 0; i < S->drop_top; i++) lying += S->drops[i].used && S->drops[i].stack.item == (u16)logs && v3_dist(S->drops[i].pos, S->layout->nodes[n].pos) < 4 ? S->drops[i].stack.count : 0;
        CHECK(got + lying >= 1 && got + lying <= 30, "%s gave %d logs and left %d lying", C.nodes[type].id, got, lying);
    }
    CHECK(S->layout->wood_count > 500, "the flat forest has %d trees of the woods", S->layout->wood_count);

    /* A big tree is more wood than one carries: he is not slowed to a crawl, the rest lies at the tree */
    {
        player *const p = &S->players[pa];
        for (int i = 1; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
        p->bag[1] = stack_make(&C, logs, 20, 50);
        /* ballast: stones for all but 40 kg of what he carries */
        for (int left = (int)((content_carry(&C) - 40) / 0.5f), i = 2; left > 0; i++, left -= 100) p->bag[i] = stack_make(&C, content_find_item(&C, "stone"), mini(left, 100), 50);
        online_run(&O, 4);
        const u32 n = work(content_find_node(&C, "tree_pine_b"), STAT_chop);
        online_run(&O, 4);
        int lying = 0;
        for (int i = 0; n != NONE32 && i < S->drop_top; i++) lying += S->drops[i].used && S->drops[i].stack.item == (u16)logs && v3_dist(S->drops[i].pos, S->layout->nodes[n].pos) < 4 ? S->drops[i].stack.count : 0;
        CHECK(p->carry_weight <= p->carry_max + 0.01f && p->carry_weight > p->carry_max - 3 && lying >= 10, "an old pine on top of 20 logs: %.1f of %.1f kg carried, %d logs lie there", (double)p->carry_weight, (double)p->carry_max, lying);
        /* the pile is fetched load by load: what he has room for, and with none one more by his own choice */
        p->bag[1].count = 14;
        online_run(&O, 4);
        u32 pile = NONE32;
        for (int i = 0; n != NONE32 && i < S->drop_top; i++) if (S->drops[i].used && S->drops[i].stack.item == (u16)logs && v3_dist(S->drops[i].pos, S->layout->nodes[n].pos) < 4) pile = (u32)i;
        if (pile != NONE32) {
            static sim_input in[MAX_PLAYERS];
            for (int k = 0; k < 2; k++) {
                const int had = slots_count(p->bag, BAG_SLOTS, logs), lay = S->drops[pile].stack.count, room = (int)((p->carry_max - p->carry_weight) / 1.5f + 1e-3f);
                const sim_cmd c = { .kind = CMD_INTERACT, .who = (u8)pa, .trusted = 1 };
                put_player(S, pa, S->drops[pile].pos.x, S->drops[pile].pos.z + 0.8f);
                const vec3 to = v3_sub(S->drops[pile].pos, player_eye(S, pa));
                in[pa] = O.in[A] = (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, hypotf(to.x, to.z)) };
                online_run(&O, 30);
                sim_tick(S, in, MAX_PLAYERS, &c, 1);
                const int got = slots_count(p->bag, BAG_SLOTS, logs) - had;
                CHECK(got == (k ? 1 : room) && room == (k ? 0 : room) && room < lay && S->drops[pile].stack.count == lay - got, "fetching from the pile, time %d: %d logs taken of %d with room for %d, %d lie there: %s", k, got, lay, room, S->drops[pile].stack.count, told(S, pa));
                online_run(&O, 30);
            }
            O.in[A] = (sim_input){ 0 };
        } else CHECK(0, "no pile of logs at the pine");
        for (int i = 1; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    }

    /* A foundation on every kind of plant, a floor over reeds, and a plant beside it that stays */
    for (int k = 0; k < softs; k++) {
        const u32 n = covered[k] = lone_node(soft[k]);
        floor_[k] = NONE32;
        if (n == NONE32) continue;
        const vec3 at = S->layout->nodes[n].pos;
        both_to(at, 4);
        CHECK(gone(n) == 0, "%s stands", C.nodes[soft[k]].id);
        floor_[k] = put("foundation_wood", v3_add(at, v3(0.8f, 0.1f + 1.2f * (float)(k & 1), -0.6f)));
        CHECK(gone(n) == 1, "%s grows through a foundation: %d", C.nodes[soft[k]].id, gone(n));
    }
    const u32 beside = lone_node(content_find_node(&C, "reeds"));
    both_to(S->layout->nodes[beside].pos, 4);
    const u32 by = put("foundation_wood", v3_add(S->layout->nodes[beside].pos, v3(2.2f, 0.1f, 0)));
    CHECK(gone(beside) == 0, "reeds beside it are gone too");
    CHECK(by != NONE32);

    /* Who comes later sees the same */
    online_drop(&O, B); online_run(&O, 60); online_connect(&O, B, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    pb = client_me(O.cl[B]);
    S->players[pb].cheats.god = 1;
    /* Time to grow again: under a foundation it does not, elsewhere it does */
    for (int i = 0; i < S->layout->node_count; i++) if (S->nodes[i].gone) S->nodes[i].respawn = 1;
    for (int k = 0; k < softs; k++) {
        if (covered[k] == NONE32) continue;
        both_to(S->layout->nodes[covered[k]].pos, 25); online_run(&O, 2 * SIM_HZ);
        CHECK(gone(covered[k]) == 1, "%s grows back under a foundation: %d", C.nodes[soft[k]].id, gone(covered[k]));
    }
    for (int m = 0; m < mines; m++) {
        if (dug[m] == NONE32) continue;
        both_to(S->layout->nodes[dug[m]].pos, 25); online_run(&O, 2 * SIM_HZ);
        CHECK(gone(dug[m]) == 0, "%s comes back: %d", C.nodes[mined[m]].id, gone(dug[m]));
    }
    for (int k = 0; k < DECOR_COUNT; k++) {
        if (!decor_trees[k].node || felled[k] == NONE32) continue;
        both_to(S->layout->nodes[felled[k]].pos, 25); online_run(&O, 2 * SIM_HZ);
        const phys_body *const tree = phys_get(S->phys, S->nodes[felled[k]].body);
        CHECK(gone(felled[k]) == 0 && tree && tree->box_count, "%s grows again: %d", decor_trees[k].node, gone(felled[k]));
    }

    /* From a file: still covered, and it grows again some time after the foundation is taken away */
    char path[300], error[128] = "";
    snprintf(path, sizeof path, "%s/asm-surv-test-nodes-%d.sav", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)(now_ms() * 1000));
    sim *L = world_flat(ON_SEED);
    CHECK(sim_save(S, path) == 0 && sim_load(L, path, error, sizeof error) == 0, "%s", error);
    static sim_input in[MAX_PLAYERS];
    L->cheats.no_ai = 1;
    for (int i = 0; i < 40 * SIM_HZ; i++) sim_tick(L, in, MAX_PLAYERS, 0, 0);
    for (int k = 0; k < softs; k++) if (covered[k] != NONE32) CHECK(L->nodes[covered[k]].gone, "%s is back after loading", C.nodes[soft[k]].id);
    for (int k = 0; k < softs; k++) if (floor_[k] != NONE32) piece_destroy(L, floor_[k], NOBODY);
    for (int i = 0; i < 40 * SIM_HZ; i++) sim_tick(L, in, MAX_PLAYERS, 0, 0);
    int back = 0;
    for (int k = 0; k < softs; k++) back += covered[k] != NONE32 && !L->nodes[covered[k]].gone;
    CHECK(back == softs, "%d of %d plants are back where nothing stands any more", back, softs);
    sim_destroy(L);

    /* A world from before the woods were trees: a house may stand where one grows now. The file knows the older nodes
     * only, and what was built where a tree of the woods stands has it cleared away, stump and all, for everybody */
    world_layout *const w = (world_layout *)S->layout;
    const int older = w->node_count - w->wood_count - w->cave_nodes;
    u32 inside = NONE32, crown = NONE32, far_ = NONE32;
    for (int i = older; i < w->node_count && far_ == NONE32; i++) {
        int alone = !S->nodes[i].gone && fabsf(w->nodes[i].pos.x) < 900 && fabsf(w->nodes[i].pos.z) < 900;
        for (int k = 0; k < w->node_count && alone; k++) alone = k == i || hypotf(w->nodes[k].pos.x - w->nodes[i].pos.x, w->nodes[k].pos.z - w->nodes[i].pos.z) > 8;
        for (int k = 0; k < S->piece_top && alone; k++) alone = !S->pieces[k].used || v3_dist(S->pieces[k].pos, w->nodes[i].pos) > 30;
        if (alone && inside == NONE32) inside = (u32)i; else if (alone && crown == NONE32) crown = (u32)i; else if (alone) far_ = (u32)i;
    }
    CHECK(far_ != NONE32, "three trees of the woods that stand alone");
    if (far_ != NONE32) {
        const u32 trees[2] = { inside, crown };
        for (int k = 0; k < 2; k++) {                       /* as it was: nothing to bump into there, so one could build */
            both_to(w->nodes[trees[k]].pos, 5);
            phys_remove(S->phys, S->nodes[trees[k]].body); S->nodes[trees[k]].body = PHYS_NONE;
            CHECK(put("foundation_wood", v3_add(w->nodes[trees[k]].pos, v3(k ? 1.9f : 0.3f, 0.1f, 0))) != NONE32, "a foundation %s", k ? "beside a tree" : "on a tree");
        }
        snprintf(path, sizeof path, "%s/asm-surv-test-woods-%d.sav", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)(now_ms() * 1000));
        w->node_count = older;
        const int saved = sim_save(S, path);
        w->node_count = older + w->wood_count + w->cave_nodes;
        L = world_flat(ON_SEED);
        CHECK(saved == 0 && sim_load(L, path, error, sizeof error) == 0, "%s", error);
        for (int i = 0; i < 5; i++) sim_tick(L, in, MAX_PLAYERS, 0, 0);
        CHECK(L->nodes[inside].gone == NODE_CLEARED && L->nodes[inside].body == PHYS_NONE, "a tree stands in a foundation after loading: %d", L->nodes[inside].gone);
        CHECK(L->nodes[crown].gone == NODE_CLEARED, "a tree stands with its crown through a foundation after loading: %d", L->nodes[crown].gone);
        CHECK(!L->nodes[far_].gone && L->nodes[far_].body != PHYS_NONE, "a tree far from everything is gone after loading: %d", L->nodes[far_].gone);
        int cleared = 0;
        for (int i = 0; i < L->layout->node_count; i++) cleared += L->nodes[i].gone == NODE_CLEARED;
        CHECK(cleared >= 2 && cleared < 40, "%d trees were cleared away", cleared);
        /* saved again and loaded: it knows them now, and they stay away while the house stands */
        CHECK(sim_save(L, path) == 0, "saving again");
        sim *const M = world_flat(ON_SEED);
        CHECK(sim_load(M, path, error, sizeof error) == 0 && M->nodes_known == M->layout->node_count, "%s: %d of %d nodes known", error, M->nodes_known, M->layout->node_count);
        for (int i = 0; i < M->layout->node_count; i++) if (M->nodes[i].gone) M->nodes[i].respawn = 1;
        for (int i = 0; i < 10 * SIM_HZ; i++) sim_tick(M, in, MAX_PLAYERS, 0, 0);
        CHECK(M->nodes[inside].gone == NODE_CLEARED && M->nodes[crown].gone == NODE_CLEARED && !M->nodes[far_].gone, "after loading again: %d %d %d", M->nodes[inside].gone, M->nodes[crown].gone, M->nodes[far_].gone);
        sim_destroy(M); sim_destroy(L);
        /* and online the server does the same, and tells both */
        S->nodes_known = older;
        nodes_cover_all(S);
        const u32 look[3] = { inside, crown, far_ };
        for (int k = 0; k < 3; k++) {
            both_to(w->nodes[look[k]].pos, 6); online_run(&O, 2 * SIM_HZ);
            CHECK(gone(look[k]) == (k < 2 ? NODE_CLEARED : 0), "what the players see of tree %d: %d", k, gone(look[k]));
        }
    }
    for (int i = 0; i <= 3; i++) { char old[320]; snprintf(old, sizeof old, i ? "%s.%d" : "%s", path, i); remove(old); }
    online_end(&O);
    if (g_fails) { printf("nodes: %d failures\n", g_fails); return 1; }
    puts("nodes: ok");
    return 0;
}
