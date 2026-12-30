/* The joining side. It keeps a partial copy of the server's world in an ordinary `sim`, so that scene and UI read
 * what they always read: the world itself made from the seed, the player's own body predicted (predict.h), everybody
 * else shown about 100 ms in the past, between two states the server sent. That sim is never ticked.
 * Without a sim (client_attach_bare) it is a fake player for tests and load: it joins, sends inputs and reads
 * everything, but shows nothing. */
#pragma once
#include "net/host.h"
#include "net/predict.h"

typedef enum client_state {
    CL_CONNECTING,
    CL_MAKING,          /* the server named the seed: make the world, then client_attach */
    CL_ENTERING,
    CL_PLAYING,
    CL_ENDED,           /* refused, kicked, lost: client_reason */
} client_state;

typedef struct client_config {
    const content *c;
    host_config host;               /* identity; sim and sim_addr for tests. app_hash is filled in here */
    const char *address; u16 port;
    const char *password; const u8 *pinned;
    const char *name;
} client_config;

enum { CLIENT_BANS = 256 };
typedef struct client_stats {
    u64 ticks, snapshots, snapshot_bytes, stale, malformed, events, pieces, things, own, shots, folk;
    u64 shown_ticks;                /* moving players shown, summed over ticks ... */
    u64 gap_ticks;                  /* ... of which had to be guessed ahead of the newest state */
    u64 frozen_ticks;               /* ... and of which stood still because the guess had run out */
    u64 creature_ticks, creature_gaps;   /* the same for creatures */
    u64 player_moves;               /* fresh positions of other players that arrived */
    u32 known_players, known_creatures;
    float delay_ticks;              /* how far in the past the others are shown */
} client_stats;

typedef struct client client;
client *client_create(const client_config *cfg);                   /* 0: no socket */
void client_destroy(client *cl);
client_state client_update(client *cl);                            /* takes in what arrived */
client_state client_state_of(const client *cl);
u64 client_seed(const client *cl);
world_map client_map(const client *cl);
int client_gen(const client *cl);
void client_attach(client *cl, sim *s);                            /* a world made by sim_create from client_seed, client_map and client_gen. Stays the caller's */
void client_attach_bare(client *cl, u64 terrain, u64 layout);      /* no world: only its hashes, to be let in */
/* One tick of 1/60 s while playing: the held controls go out and move the own body at once, commands go out,
 * everybody else is put where they were a moment ago, and s->events holds what there is to hear. */
void client_tick(client *cl, const sim_input *held, const sim_cmd *cmds, int count);
u32 client_me(const client *cl);
int client_settled(const client *cl);                              /* the surroundings and the own bag have arrived: the world can be shown */
u32 client_render_tick(const client *cl);                         /* the server tick the others are shown at */
int client_reason(const client *cl, const char **text);
const char *client_name(const client *cl, u32 player);
/* The list, the server and the talk, for the menus. All of it is the server's word. */
const proto_roster *client_player(const client *cl, u32 player);   /* 0 when nobody has that place */
const proto_info *client_info(const client *cl);                   /* name "" until it came */
int client_say(client *cl, int kind, const char *text);            /* CHAT_ALL or CHAT_CREW. 0 sent; the server limits how often */
int client_chat_next(client *cl, proto_chat *out);                 /* 1: a line was taken out. The last 32 unread are kept */
int client_bans(const client *cl, u64 *ids, char (*names)[PROTO_NAME], int max);   /* what the server told us as its admin */
int client_case_next(client *cl, char out[PROTO_CASE]);            /* 1: a case of the guard, one line of JSON; admins and wardens get them */
u32 client_hushed(client *cl);                                     /* tenths of a second the server asked us to keep quiet for after our last line, once; 0 none */
int client_pipes(const client *cl, u32 dev, own_pipes *out);        /* 1: the server told the water network of this device, which we look at */
int client_left(const client *cl, vec3 *out, int max);              /* where our remains lie that still hold something, the last death first, to the metre */
int client_mate(const client *cl, u32 who, vec3 *pos);              /* 1: that player is of our crew, and there to the metre, wherever that is */
int client_word_next(client *cl, proto_chat *out);                 /* the server's own lines once more, for the console: a second reader of the same lines */
int client_admin(client *cl, const char *line);                    /* a console line for the server; the answer comes as chat of kind CHAT_SERVER */
host *client_host(client *cl);
host_conn client_conn(const client *cl);
const predict *client_predict(const client *cl);
void client_get_stats(const client *cl, client_stats *out);
void client_reset_stats(client *cl);                               /* and the prediction's counts */
int client_acts(const client *cl, u32 who);                          /* ACT_ flags of another player, 0 when he is not known here */
int client_shown(const client *cl, int kind, u32 index, vec3 *pos);   /* is that player or creature known here, and where is it shown? */
