#pragma once
#include "app/app.h"
#include "ui/ui.h"

/* evdev codes */
enum { K_ESC = 1, K_1 = 2, K_BACKSPACE = 14, K_TAB = 15, K_Q = 16, K_W, K_E, K_R, K_T, K_Y, K_U, K_I, K_O, K_P, K_ENTER = 28, K_LCTRL = 29,
       K_A = 30, K_S, K_D, K_F, K_G, K_H, K_J, K_K, K_L, K_GRAVE = 41, K_LSHIFT = 42, K_Z = 44, K_X, K_C, K_V, K_B, K_N, K_M, K_SPACE = 57,
       K_F1 = 59, K_F2, K_F3, K_F5 = 63, K_F9 = 67, K_F11 = 87, K_F12 = 88, K_KP_ENTER = 96, K_HOME = 102, K_UP = 103, K_PGUP = 104, K_LEFT = 105, K_RIGHT = 106,
       K_END = 107, K_DOWN = 108, K_PGDN = 109, K_DELETE = 111 };

/* hud.c */
void hud_draw(sim *s);
void hud_event(sim *s, const sim_event *e);
void hud_reset(void);
void hud_note(color c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#define C_LOST RGBA(250, 214, 96, 255)                  /* where one's things lie */
/* harm.c: blows taken and dealt, the cause of death, the way back to one's things */
void harm_reset(void);
void harm_event(const sim *s, const sim_event *e);
void harm_frame(const sim *s);
void pain_draw(const sim *s);                           /* from which side */
void hud_over_window(sim *s, rect r, float free_x);     /* notes, title and raid above an open window: behind it nobody sees them */
int foe_is(u32 creature);                               /* its name stands at the top */
int foe_draw(const sim *s);                             /* whom one hit last, at the top. 1: it is there */
float creature_health(const sim *s, u32 creature);      /* 0..1 */
const char *death_cause(void);                          /* "" when unknown */
int grave_marks(vec3 *out, int max);                    /* where one's things lie, the last death first */
int grave_empty(const sim *s, u32 at);                  /* a box with one's things */
/* emotes.c: X tapped waves, held it opens a wheel of emotes */
int emote_keys(const eng_input *in, int allowed);       /* once a frame. 1: the wheel has the mouse */
void emote_draw(void);
/* inventory.c */
void inventory_draw(sim *s, rect r);
void slot_draw(sim *s, rect r, u32 slot, int hotkey);   /* a live slot: drag, drop, tooltip */
void slots_forget(void);                                /* the window went: nothing is dragged any more */
void slots_end(sim *s);                                 /* the dragged stack and the box that splits one, call after all slots */
/* split.c */
void split_open(sim *s, u32 slot);                      /* nothing happens for less than two */
void split_draw(sim *s);
void split_close(void);
int split_escape(void);                                 /* 1: Esc closed it */
void item_tooltip(const sim *s, const item_stack *st);
void stack_icon(const sim *s, rect r, const item_stack *st);
color quality_color(int quality);
/* craft.c */
void craft_draw(sim *s, rect r);
void craft_select(int recipe);
void craft_closed(void);                                /* the window went: what was searched for goes too */
int craft_best_source(const content *c, u16 item);                /* node index, -1 without: what gives by far the most of it */
void craft_sources(const content *c, const ingredient *q, char *out, size_t size);     /* "Fallen branches, Dead tree" */
const char *station_text(int station);                   /* what the player calls it: "arc furnace", "by hand" */
int craft_have(const sim *s, const ingredient *q);      /* how many in the bag and the chests around would do */
const stock_list *chests_around(const sim *s);          /* what lies in them, looked up once a frame */
/* "12 of 8 (9 in chests)" */
void have_text(char *out, size_t size, int own, int need, int stored);
/* research.c */
void research_draw(sim *s, rect r);
void research_opened(void);                             /* the window came up: a table within reach is used, as E would */
/* machine.c: what a device does, has left and gives */
int machine_burns(const piece_def *p);
float machine_fuel(const sim *s, u32 dev);              /* seconds, what is in its box included */
int machine_powered(const sim *s, u32 dev);             /* something on its grid could give power */
const char *machine_time(float seconds);                /* "40 s", "12 min" */
float machine_state(sim *s, float x, float y, float w, u32 dev);       /* the lines for its window; returns their height */
const char *raid_cause(const sim *s, vec3 at);          /* the line under "Raid incoming" */
/* lessons.c: how many of the first steps are done, per world and player */
void lessons_init(const char *path);
void lessons_enter(const u8 *server_key);               /* 0: a game of one's own */
int lessons_learned(void);
void lessons_learn(int step);
/* build_menu.c */
void build_draw(sim *s, rect r);
void cost_line(sim *s, float x, float y, const amount *cost, int count, float size);
/* map.c */
void map_draw(sim *s, rect r);
/* menus.c */
void title_draw(void);
void loading_draw(float progress, const char *what);
void pause_draw(void);
void submenu_draw(void);                                /* settings, load, new game, help, multiplayer, players */
void menu_back_drop(float strength);                    /* dark behind the text of a menu, ash in the air */
void dead_draw(sim *s);
void won_draw(sim *s);
/* console_ui.c */
void console_draw(void);

/* What the menus ask the main loop to do */
void game_new(u64 seed, world_map map);
void game_load(const char *name);
int game_save(const char *name);
void game_leave(void);
struct online_options;
void game_online(const struct online_options *o);       /* joins or hosts; the loading screen shows until the world is entered */
int game_save_path(char *out, size_t size, const char *name);   /* 0 ok. -1: no name for a file */
typedef struct save_info { char name[64]; u64 seed; world_map map; double time; i64 written; } save_info;
int saves_list(save_info *out, int max);                /* newest first */
