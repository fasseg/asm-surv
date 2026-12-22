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
    int count, one_address; u64 ticks, terrain, layout;      /* one_address: everybody comes from the same house */
    char name[ON_MAX][PROTO_NAME];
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
/* The client in place i connects: with the key of that place, so coming again is coming back */
static void online_connect(online *o, int i, int full, const char *name) {
    u8 seed[32] = { (u8)i, (u8)(i >> 8), 77 };
    char addr[32];
    client_config cfg = { .c = &C, .address = ON_SERVER, .name = name };
    if (o->one_address) snprintf(addr, sizeof addr, "10.9.9.9:%d", 5000 + i); else snprintf(addr, sizeof addr, "10.1.%d.%d:5000", i / 200, 1 + i % 200);
    sec_identity_from_seed(&o->cid[i], seed);
    host_defaults(&cfg.host, 0);
    cfg.host.identity = &o->cid[i]; cfg.host.sim = o->net; cfg.host.sim_addr = addr;
    o->cl[i] = client_create(&cfg);
    o->full[i] = (u8)full;
    snprintf(o->name[i], sizeof o->name[i], "%s", name);
    if (!o->cl[i]) { printf("no client\n"); exit(1); }
}
static int online_join(online *o, int full, const char *name) { const int i = o->count++; online_connect(o, i, full, name); return i; }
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
/* The same player once more: a new program, the old key */
[[maybe_unused]] static void online_again(online *o, int i) { const int full = o->full[i]; char name[PROTO_NAME]; snprintf(name, sizeof name, "%s", o->name[i]); if (o->cl[i]) online_drop(o, i); online_connect(o, i, full, name); }
static void online_end(online *o) {
    for (int i = 0; i < o->count; i++) { client_destroy(o->cl[i]); if (o->world[i]) sim_destroy(o->world[i]); }
    server_destroy(o->sv);
    net_sim_destroy(o->net);
}

/* --- players without a face, who play by the rules ---
 * Orders and held keys as players_fixture.h's driver makes them, without sense or purpose, but sent as a client sends them:
 * one order at a time, over the line. Every fourth is a hunter: he turns to what is near as fast as a hand does,
 * goes for it and strikes or shoots. The guard must find nothing in any of them. */
typedef struct bots { driver d; float yaw[ON_MAX], pitch[ON_MAX]; u64 orders, strikes; } bots;
[[maybe_unused]] static void bots_step(online *o, bots *b, const sim *s, int t) {
    drive(&b->d, s);
    for (int i = 0; i < o->count; i++) {
        if (!o->cl[i] || client_state_of(o->cl[i]) != CL_PLAYING) continue;
        const u32 slot = client_me(o->cl[i]);
        const player *const p = &s->players[slot];
        sim_input in = b->d.in[slot];
        if (i % 4 == 0 && !p->life.dead) {
            const vec3 eye = player_eye(s, slot);
            int best = -1; float near = 30;
            for (int k = 0; k < s->creature_top; k++) {
                const creature *const c = &s->creatures[k];
                if (c->used && c->mode != CM_DEAD && v3_dist(c->body.pos, eye) < near) { near = v3_dist(c->body.pos, eye); best = k; }
            }
            if (best >= 0) {
                const creature *const c = &s->creatures[best];
                const vec3 to = v3_sub(v3_add(c->body.pos, v3(0, s->c->creatures[c->def].height * 0.5f, 0)), eye);
                /* a wrist: 7 rad/s at most, never quite still, never quite on the spot */
                const float want_yaw = atan2f(-to.x, -to.z) + 0.03f * sinf((float)(t + i * 17) * 0.11f), want_pitch = atan2f(to.y, hypotf(to.x, to.z)) + 0.02f * sinf((float)(t + i * 5) * 0.07f);
                const float dy = remainderf(want_yaw - b->yaw[i], 2 * PI_F), dp = want_pitch - b->pitch[i];
                b->yaw[i] = remainderf(b->yaw[i] + clampf(dy * 0.25f, -0.12f, 0.12f), 2 * PI_F);
                b->pitch[i] = clampf(b->pitch[i] + clampf(dp * 0.25f, -0.08f, 0.08f), -1.4f, 1.4f);
                const int on = fabsf(dy) < 0.12f && fabsf(dp) < 0.15f;
                in = (sim_input){ .yaw = b->yaw[i], .pitch = b->pitch[i], .move_z = near > 2.2f ? -1 : 0, .sprint = near > 12, .attack = on && (t + i * 3) % 45 < 30, .aim = on && near > 6 };
                b->strikes += in.attack && (t + i * 3) % 45 == 0;
            } else { b->yaw[i] = in.yaw; b->pitch[i] = in.pitch; }
        }
        o->in[i] = in;
    }
    for (int k = 0; k < b->d.n; k++) {
        const u32 slot = b->d.cmd[k].who;
        for (int i = 0; i < o->count; i++) {
            if (!o->cl[i] || client_state_of(o->cl[i]) != CL_PLAYING || client_me(o->cl[i]) != slot || o->has_cmd[i]) continue;
            o->cmd[i] = b->d.cmd[k]; o->has_cmd[i] = 1; b->orders++;
        }
    }
    b->d.n = 0;
}
/* What the guard holds against the players that are here: the worst verdict; the evidence is printed when there is any */
[[maybe_unused]] static int bots_verdict(server *sv, int say) {
    guard *const g = server_guard(sv);
    int worst = VERDICT_CLEAR;
    u32 count[EVI_COUNT] = { 0 };
    float top = 0;
    for (u32 id = 1; id < 4 * MAX_PLAYERS; id++) {
        const guard_record *const r = guard_find(g, id);
        if (!r) continue;
        worst = maxi(worst, r->verdict);
        top = maxf(top, guard_score(r));
        for (int k = 0; k < EVI_COUNT; k++) count[k] += r->count[k];
        if (r->verdict != VERDICT_CLEAR && say) { char text[1024]; if (guard_case_json(g, id, text, sizeof text)) printf("    %s\n", text); }
    }
    if (say) {
        printf("  the guard: worst verdict %d, highest score %.1f; noted", worst, (double)top);
        for (int k = 0; k < EVI_COUNT; k++) if (count[k]) printf(" %s x%u", evidence_name((evidence)k), count[k]);
        printf("\n");
    }
    return worst;
}
