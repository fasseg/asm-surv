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
    u32 dug[MAX_NODE_DEFS], covered[MAX_NODE_DEFS], floor_[MAX_NODE_DEFS];
    int pick = -1;
    for (int i = 0; i < C.item_count; i++) if (C.items[i].stats.v[STAT_mine] > (pick < 0 ? 0 : C.items[pick].stats.v[STAT_mine]) && C.items[i].stats.v[STAT_energy_use] <= 0) pick = i;
    for (int m = 0; m < mines; m++) {
        const u32 n = dug[m] = lone_node(mined[m]);
        if (n == NONE32) continue;
        const vec3 at = S->layout->nodes[n].pos;
        both_to(at, 1.6f * S->layout->nodes[n].scale);
        CHECK(gone(n) == 0, "%s stands", C.nodes[mined[m]].id);
        player *const p = &S->players[pa];
        p->hotbar = 0; p->bag[0] = stack_make(&C, pick, 1, 100);
        const vec3 to = v3_sub(v3_add(at, v3(0, 0.4f, 0)), player_eye(S, pa));
        O.in[A] = (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, hypotf(to.x, to.z)), .attack = 1 };
        int seen[2] = { 0, 0 }, t = 0;
        const float full = S->nodes[n].hp;
        for (; t < 90 * SIM_HZ && !(seen[0] && seen[1]); t++) {
            if (S->nodes[n].hp > full * 0.3f && S->nodes[n].hp < full * 0.9f) S->nodes[n].hp = full * 0.3f;       /* the middle is like the rest */
            online_step(&O);
            for (int v = 0; v < 2; v++) for (int k = 0; k < O.world[v ? B : A]->event_count; k++) {
                const sim_event *const e = &O.world[v ? B : A]->events[k];
                seen[v] += e->kind == EV_NODE_GONE && e->index == n;
            }
        }
        O.in[A] = (sim_input){ 0 };
        online_run(&O, 60);
        CHECK(seen[0] == 1 && seen[1] == 1 && gone(n) == 1, "%s mined for %.0f s: news %d and %d, gone %d (%.1f left)", C.nodes[mined[m]].id, (double)t / SIM_HZ, seen[0], seen[1], gone(n), (double)S->nodes[n].hp);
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
    for (int i = 0; i <= 3; i++) { char old[320]; snprintf(old, sizeof old, i ? "%s.%d" : "%s", path, i); remove(old); }
    online_end(&O);
    if (g_fails) { printf("nodes: %d failures\n", g_fails); return 1; }
    puts("nodes: ok");
    return 0;
}
