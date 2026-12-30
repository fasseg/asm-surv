/* A world that people join. Owns the simulation, the guard and the host; one call runs one tick of 1/60 s:
 * take in what arrived, carry out commands and inputs, tell every client what it may know.
 * Clients send held controls and wishes, never results. Nothing secret (sim.secret, the dice, other people's
 * numbers) is ever written into a packet: tests/test_online_join.c searches everything sent for it. */
#pragma once
#include "net/host.h"
#include "net/snapshot.h"
#include "guard/guard.h"
#include "net/things.h"
#include "net/own.h"

enum { SERVER_JOIN_SECONDS = 180 };     /* from connecting to playing: making the world takes a slow machine a while */
typedef struct server_config {
    const content *c;
    u64 seed;
    world_map map; int gen;         /* of the world to make */
    sim *world;                     /* optional: a ready world instead of making one from the seed. The server takes it over */
    host_config host;               /* identity, port, password, name, limits. app_hash and listen are filled in here */
    sim_rules rules;                /* pvp, raze, decay */
    guard_rules guard;
    const u8 *owner;                /* optional: whose key gets player 0, the character of a hosted single-player world */
    const u8 (*admins)[SEC_KEY]; int admin_count;   /* whose console lines are carried out here */
    const u8 (*wardens)[SEC_KEY]; int warden_count; /* who is sent the guard's cases and hunts: a player like any other in all else (docs/cheating.md) */
    const char *ban_file;           /* optional: the banned keys, kept between runs */
    int newcomers;                  /* keys never seen here that one address (IPv4, or IPv6 /64) may bring in a day. 0 = any number */
    const char *guard_file;         /* optional: what the guard knows of players, kept between runs */
    const char *case_file;          /* optional: one line of JSON whenever a case opens or is proven */
    int quiet;
    const char *note;               /* shown to whoever comes in */
    /* tests */
    int no_rewind;                  /* attacks meet the others where they are now, not where the attacker saw them */
    u64 secret;                     /* 0: drawn from the system. Otherwise the dice and the guard start from this */
    void (*spy)(void *user, u32 player, int stream, const void *data, u32 len);   /* every message before it is sealed. player: NOBODY before it has a body */
    void *spy_user;
} server_config;

typedef struct server_stats {
    u64 ticks, inputs, inputs_late, inputs_idle, commands, commands_refused, snapshots, snapshot_bytes, event_bytes, thing_bytes, own_bytes, shot_bytes, rewinds, rays;
    u64 chat, admin, admin_refused, cases, bans, newcomers_refused;
    u64 own_parts[OWN_PARTS];       /* messages with: bag, craft queue, research, skills, the rest, open container, open device, one's person, one's looks, one's remains, the raids that concern one, pipes, the chests one draws on */
    u64 folk_bytes;
    int players;
    float rewind_ms_max;
} server_stats;

typedef struct server server;
server *server_create(const server_config *cfg);    /* 0: no socket */
void server_destroy(server *sv);
void server_tick(server *sv);
sim *server_sim(server *sv);
host *server_host(server *sv);
guard *server_guard(server *sv);
void server_get_stats(const server *sv, server_stats *out);
u32 server_input_done(const server *sv, u32 player);                /* the number of that player's last input that was carried out */
host_conn server_conn(const server *sv, u32 player);                /* 0 when that player is not connected */
const interest *server_interest(const server *sv, u32 player);     /* whom that player is told about, 0 when not connected */
const char *server_name(const server *sv, u32 player);
/* Bans go by key and outlast the server. who: a place; the player in it is put out at once. 0 ok */
int server_ban(server *sv, u32 player);
int server_unban(server *sv, u64 id);
int server_kick(server *sv, u32 player, const char *why);          /* out now, and no body stays behind */
int server_bans(const server *sv, u64 *ids, char (*names)[PROTO_NAME], int max);
void server_notice(server *sv, u32 player, const char *text);       /* a line from the server itself; NOBODY: to everybody */
void server_command(server *sv, const sim_cmd *cmd);                /* the owner's console: carried out with the next tick */
