/* A server and its clients in one process on the simulated network, for tests/test_online_*.c.
 * Full clients keep a world of their own (flat ground, the game's content); bare ones only talk. */
#pragma once
#include "players_fixture.h"
#include "net/server.h"
#include "net/client.h"

enum { ON_MAX = MAX_PLAYERS + 4, ON_SEED = 7 };
#define ON_SERVER "10.0.0.1:7777"

typedef struct online {
    net_sim *net; server *sv;
    sec_identity sid, cid[ON_MAX];
    client *cl[ON_MAX]; sim *world[ON_MAX]; u8 full[ON_MAX];
    sim_input in[ON_MAX];
    sim_cmd cmd[ON_MAX]; u8 has_cmd[ON_MAX];      /* one command for the next step */
    int count; u64 ticks, terrain, layout;
} online;

static void online_start(online *o, sim *world, const net_link *wire, server_config cfg) {
    u8 seed[32] = { 1, 2, 3 };
    memset(o, 0, sizeof *o);
    o->net = net_sim_create(99);
    if (wire) net_sim_link(o->net, wire);
    (void)crowd; (void)now_ms;
    sec_identity_from_seed(&o->sid, seed);
    host_defaults(&cfg.host, 1);
    cfg.host.identity = &o->sid; cfg.host.sim = o->net; cfg.host.sim_addr = ON_SERVER; cfg.host.max_conns = ON_MAX;
    cfg.c = &C; cfg.world = world; cfg.quiet = 1;
    if (!cfg.secret) cfg.secret = 0x5eed5ec2e7ull;
    o->sv = server_create(&cfg);
    if (!o->sv) { printf("no server\n"); exit(1); }
    o->terrain = proto_terrain_hash(world->ground); o->layout = proto_layout_hash(world->layout);
}
static int online_join(online *o, int full, const char *name) {
    const int i = o->count++;
    u8 seed[32] = { (u8)i, (u8)(i >> 8), 77 };
    char addr[32];
    client_config cfg = { .c = &C, .address = ON_SERVER, .name = name };
    snprintf(addr, sizeof addr, "10.1.%d.%d:5000", i / 200, 1 + i % 200);
    sec_identity_from_seed(&o->cid[i], seed);
    host_defaults(&cfg.host, 0);
    cfg.host.identity = &o->cid[i]; cfg.host.sim = o->net; cfg.host.sim_addr = addr;
    o->cl[i] = client_create(&cfg);
    o->full[i] = (u8)full;
    if (!o->cl[i]) { printf("no client\n"); exit(1); }
    return i;
}
static void online_step(online *o) {
    server_tick(o->sv);
    for (int i = 0; i < o->count; i++) {
        client *const cl = o->cl[i];
        if (!cl) continue;
        if (client_update(cl) == CL_MAKING) {
            if (o->full[i]) { o->world[i] = world_flat(client_seed(cl)); client_attach(cl, o->world[i]); }
            else client_attach_bare(cl, o->terrain, o->layout);
        }
        client_tick(cl, &o->in[i], &o->cmd[i], o->has_cmd[i]);
        o->has_cmd[i] = 0;
    }
    /* 60 steps make a second exactly */
    net_sim_advance(o->net, o->ticks % 3 ? 16667 : 16666);
    o->ticks++;
}
[[maybe_unused]] static void online_run(online *o, int ticks) { for (int i = 0; i < ticks; i++) online_step(o); }
[[maybe_unused]] static int online_playing(const online *o) { int n = 0; for (int i = 0; i < o->count; i++) n += o->cl[i] && client_state_of(o->cl[i]) == CL_PLAYING; return n; }
[[maybe_unused]] static void online_drop(online *o, int i) { client_destroy(o->cl[i]); o->cl[i] = 0; if (o->world[i]) sim_destroy(o->world[i]); o->world[i] = 0; }
static void online_end(online *o) {
    for (int i = 0; i < o->count; i++) { client_destroy(o->cl[i]); if (o->world[i]) sim_destroy(o->world[i]); }
    server_destroy(o->sv);
    net_sim_destroy(o->net);
}
