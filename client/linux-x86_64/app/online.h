/* A world that lives on a server: joining one, or hosting one in this process and joining that.
 * main.c asks online_active() and hands the frame over; a game of one's own never comes through here. */
#pragma once
#include "app/app.h"
#include "net/proto.h"

typedef struct online_options {
    const char *address, *name, *key; u64 seed; world_map map; int port, host;    /* seed, map: of the new world to host */
    const char *password;                       /* joining: what to say; hosting: what to ask. 0 = none */
    const u8 *pinned;                           /* joining: the key this server showed last time */
    const char *server_name, *save;             /* hosting: the save file to go on with, 0 = a new world from the seed */
    int slots, pvp, raze;                       /* hosting. slots 0 = 8 */
} online_options;
/* How far joining has come */
typedef enum online_stage { ONLINE_KNOCK, ONLINE_WORLD, ONLINE_ENTER, ONLINE_STOPPING } online_stage;

int online_start(const online_options *o);      /* 0 ok. The loading screen shows until the world is entered */
int online_active(void);
void online_frame(float dt);                    /* network, world making, the hosted server's ticks */
float online_ticks(sim_input *held, float dt);  /* while in the world: what run_ticks does for a game of one's own. Returns the part of a tick left over */
void online_leave(void);                        /* the world itself stays the caller's (g.s) */
const char *online_name(u32 who);               /* "" when nobody */
/* For the menus (net/proto.h has the types). The list and the server's card are the server's word. */
const proto_roster *online_player(u32 who);     /* name, crew, role, ping; 0 when nobody has that place or not online */
const proto_info *online_info(void);            /* 0 when not online */
u32 online_me(void);
int online_say(int kind, const char *text);     /* CHAT_ALL or CHAT_CREW; 0 sent */
int online_chat(proto_chat *out);               /* 1: the next unread line */
int online_admin(const char *line);             /* a console line for the server, answered as CHAT_SERVER; 0 sent */
int online_aiming(u32 who);                     /* another player has his sights up */
/* for the screens in ui/online.c, which are told the rest through its online_ended, online_joined and online_heard */
u32 online_own_look(const char *key);           /* the look that goes with the key in that file, the one servers see. 0: no key */
int online_hosting(void);
online_stage online_stage_now(void);
void online_cancel(void);                       /* stops joining, at once or as soon as the world in the making lets go */
sim *online_world(void);                        /* the world this process hosts, to save it. 0 otherwise */
void online_feed_frame(void);                   /* fills online_now */
int online_kick(u32 who, const char *why);      /* 0 = done, for these three */
int online_ban_player(u32 who);
int online_unban(u64 id);
/* main.c: this world is the one played now */
void app_enter_world(sim *s, u32 who);
void app_leave_world(void);
