/* State shared by the main loop, the world view and the UI screens. */
#pragma once
#include "app/visual.h"
#include "app/settings.h"
#include "audio/audio.h"

typedef enum mode { MODE_TITLE, MODE_LOADING, MODE_GAME } mode;
typedef enum window { WIN_NONE, WIN_INVENTORY, WIN_CRAFT, WIN_RESEARCH, WIN_MAP, WIN_BUILD, WIN_STATION, WIN_CREW, WIN_PAUSE, WIN_SETTINGS, WIN_LOAD, WIN_NEW, WIN_HELP,
    WIN_ONLINE, WIN_PLAYERS } window;                       /* from WIN_PAUSE on: menus, no part of the game */
typedef enum build_tool { BUILD_PLACE, BUILD_LINK_POWER, BUILD_LINK_WATER, BUILD_LINK_ITEM, BUILD_REPAIR, BUILD_UPGRADE, BUILD_REMOVE } build_tool;

typedef struct app {
    int aiming;                            /* right button held, for the camera */
    float scope;                                            /* 0..1: how far the eye is behind a telescopic sight */
    content c;
    sim *s;
    u32 me;                                /* the player this screen shows and steers: 0 in a game of one's own */
    mode mode;
    window win, win_back;
    int console, third_person, headless, freeze;           /* freeze: the simulation stands still */
    float third_angle;                                      /* the camera is this far around the player, 0 behind */
    /* Building */
    int building, build_def; build_tool build_tool; float build_yaw; placement ghost; u32 link_from;
    /* Commands for the next tick */
    sim_cmd cmds[64]; int cmd_count;
    float yaw, pitch;                                      /* the live view, sampled by each tick */
    /* View */
    vec3 eye; float eye_yaw, eye_pitch, fov;
    float time;                                            /* real seconds since start */
    int debug_boxes, debug_nets, debug_ai, stat;           /* overlays */
    float hurt, won;
    char save_name[64];
} app;
extern app g;
/* The local player. App and UI see the world through this one and through g.me; nothing else names a player. */
static inline player *me(void) { return &g.s->players[g.me]; }

void app_cmd(cmd_kind kind, u32 a, u32 b, u32 n);
void app_command(const sim_cmd *cmd);
void app_open(window w);
u32 app_own_look(void);                /* what goes with this machine's key, 0 without one */
void app_follow_opened(void);          /* after every tick: a chest or station that opened gets its window */

/* scene.c */
void scene_init(void);
void scene_attach(sim *s);                                 /* a new or loaded world, or 0 for the title screen */
void scene_before_tick(const sim *s);
void scene_after_tick(sim *s);                             /* events to sounds and particles */
void scene_frame(sim *s, float alpha, float dt);           /* camera, instances, weather, lights */
int scene_outside(void);                                    /* the camera shows the player: by choice, or because he sits, lies, waves or is dead */
int scene_person(u32 who, vec3 *head);                     /* another player's head as shown in this frame. 0: not to be seen */
float online_talks(u32 who);                               /* ui/online.c: seconds a chat line of theirs still shows */
void scene_line(vec3 a, vec3 b, u32 color, float width);
void scene_crowd(int count, u32 seed);                     /* up to 128 dressed people ahead of the player, to measure with. 0 removes them. The seed picks their looks and gear */

/* fx.c: particles */
typedef enum burst { BURST_CHIPS, BURST_SPARKS, BURST_DUST, BURST_BLOOD, BURST_SMOKE, BURST_FIRE, BURST_EXPLOSION, BURST_SPLASH, BURST_ENERGY, BURST_LEAVES } burst;
void fx_burst(burst kind, vec3 pos, vec3 normal, float amount, u32 color);
void fx_fire(vec3 pos, float size, float dt);
void fx_torch(vec3 pos, vec3 vel, float size, float dt);   /* flame of a torch in the hand */
void fx_smoke(vec3 pos, float size, float dt, u32 color);
void fx_flash(vec3 pos, float radius, const float rgb[3], float seconds);
void fx_beam(vec3 a, vec3 b, u32 color, float width, float seconds);
void fx_frame(vec3 eye, vec3 wind, float dt);
int fx_lights(eng_light *out, int max);
void fx_reset(void);
