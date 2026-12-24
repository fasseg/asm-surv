/* Multiplayer on the screen: finding and hosting servers, joining, chat, players, name tags.
 * The screens read `online_now` and nothing else of the network; app/online.c fills it once a frame. What it leaves
 * empty is not shown. What a player does goes out through the functions of app/online.h. */
#pragma once
#include "app/app.h"
#include "ui/online_data.h"
#include "ui/ui.h"

typedef struct online_person {
    u8 here, admin;
    u8 pos_known;                      /* crew members only, wherever they are: pos is fresh */
    u16 crew;                          /* 0 = none */
    u16 ping_ms;                       /* 0 = unknown */
    u64 id;                            /* the same in every session on this server, tells nothing else about him. 0 = unknown */
    char name[PLAYER_NAME], crew_name[CREW_NAME];
    vec3 pos;
} online_person;
typedef struct online_ban { u64 id; char name[PLAYER_NAME]; } online_ban;
enum { ONLINE_BANS = 256 };
typedef struct online_feed {
    int on;                            /* in a world with others */
    char server[SERVER_NAME];          /* "" = the name it was found under */
    char note[160];                    /* what the server tells whoever comes in */
    int slots, hosting;                /* hosting: the world runs in this process */
    int can_chat, can_kick, can_ban;   /* what this player may do here, now */
    float stay, stay_fight;            /* seconds the body stays after leaving, in peace and after a fight. 0 = unknown */
    online_person people[MAX_PLAYERS];
    online_ban bans[ONLINE_BANS]; int ban_count;
    vec3 left[6]; int left_count;      /* where one's remains lie that still hold something, the last death first */
    struct { u32 dev; float made, used, stored, capacity; int dirty; } pipes;      /* the water network of the device one looks at. dev NONE32: not told */
} online_feed;
extern online_feed online_now;

/* app/online.c tells */
void online_ended(int reason, int was_playing, const char *text);   /* a net_reason, FAIL_LOCAL, or NET_OK when the player stopped it. text: what the other side said, untrusted */
void online_joined(const u8 server_key[32]);
void online_heard(talk_kind kind, u32 who, const char *text);       /* a line of chat, or news (who = NOBODY) */
void online_hushed(float seconds);                                  /* the server refused our last line for so long */

/* main.c, menus.c, hud.c, map.c */
void online_ui_init(const char *book_path, const char *player_name);   /* player_name: from the command line, may be 0 */
void online_page(rect r);                           /* the sheet beside the title */
void online_players_page(rect r);                   /* mute, and for the host: kick and ban */
void online_loading(void);
void online_hud(sim *s);                            /* chat, player list, name tags */
int online_keys(const eng_input *in);               /* before the game sees them. 1: the keyboard is taken */
int online_escape(void);                            /* 1: Esc closed something of ours */
int online_chatting(void);
void online_going(const char *address);              /* a server is tried: its address is offered again afterwards */
void online_open(void);                             /* the page, from the title */
void online_compass(vec3 from, float cx, float y, float half, float *best, char *label, size_t size, float *label_x, color *label_c);
void online_map(float x0, float y0, float size);
int online_save_is(const char *name);               /* a save of a shared world: it is hosted, not played alone */
void online_host_save(const char *name);            /* the hosting page with that save */
const char *online_player_name(void);
const char *online_server_name(void);

/* online_demo.c: made-up people, servers and errors to look at the screens. Behind `ui.demo`, a cheat */
typedef struct online_demo { int on, people, servers; } online_demo;
extern online_demo online_demo_now;
void online_demo_command(int argc, const char **argv);
void online_demo_frame(void);
struct lobby_info;
int online_demo_lan(struct lobby_info *out, int max);
/* online.c, for the demo */
void online_show_failure(int reason, int was_playing, const char *text);
void online_show_key_change(const u8 old_key[32], const u8 new_key[32]);
social_book *online_book(void);
