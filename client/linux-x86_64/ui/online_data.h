/* What the multiplayer screens know, without drawing and without a network: texts of strangers made harmless,
 * addresses, the remembered servers and their file, the chat log, words for every way a connection fails.
 * tests/test_online_ui.c runs all of it. */
#pragma once
#include "core/base.h"

enum { PLAYER_NAME = 24, SERVER_NAME = 48, CREW_NAME = 24, PASSWORD_SIZE = 64, SERVER_KEY = 32,
       ADDRESS_HOST = 112, ADDRESS_TEXT = 124, CHAT_TEXT = 200, CHAT_LINES = 200, BOOK_SERVERS = 128, BOOK_MUTES = 128 };

/* Text from outside: one line, only letters the font has ('?' for the rest), no double spaces, never longer than `out`.
 * Returns the bytes written. */
int text_clean(char *out, size_t size, const char *in);

/* --- addresses: name, name:port, 1.2.3.4:port, [v6]:port, a bare v6 --- */
typedef enum address_state { ADDRESS_OK, ADDRESS_EMPTY, ADDRESS_UNFINISHED /* nothing wrong so far */, ADDRESS_WRONG } address_state;
typedef struct server_address { char host[ADDRESS_HOST]; u16 port; u8 v6; } server_address;
address_state address_parse(server_address *a, const char *text, u16 default_port, const char **why);   /* why: a sentence for the player */
void address_text(const server_address *a, u16 default_port, char *out, size_t size);                  /* one way to write each address */

/* --- the player's file: own name, servers, who is muted, what was last hosted --- */
typedef struct server_entry {
    char address[ADDRESS_TEXT], name[SERVER_NAME];                  /* address as address_text writes it. name: the player's own word for it, or what the server said */
    char password[PASSWORD_SIZE];                                   /* only when the player asked to keep it */
    u8 key[SERVER_KEY], has_key, favourite;
    i64 joined;                                                     /* unix seconds, 0 never */
} server_entry;
typedef struct mute_entry { u64 id; char name[PLAYER_NAME]; } mute_entry;   /* id 0: the server gave none, the name has to do */
typedef struct host_wish { char name[SERVER_NAME]; int slots, port, pvp, raze; } host_wish;
typedef struct social_book {
    char me[PLAYER_NAME];
    host_wish host;
    server_entry servers[BOOK_SERVERS]; int server_count;
    mute_entry mutes[BOOK_MUTES]; int mute_count;
    int bad_lines;                                                  /* the file held something unreadable: it is kept aside before the next save */
} social_book;
void book_reset(social_book *b, u16 default_port);
void book_read(social_book *b, const char *data, size_t size, u16 default_port);   /* whatever is sound in it */
int book_load(social_book *b, const char *path, u16 default_port);  /* 0 ok, also when there is no file yet */
int book_save(social_book *b, const char *path);                    /* temp file, rename, readable by its owner only. 0 ok */
server_entry *book_find(social_book *b, const char *address);
server_entry *book_add(social_book *b, const char *address);        /* found or new. The oldest that is no favourite makes room; 0 when all are favourites */
void book_remove(social_book *b, server_entry *e);
void book_sort(social_book *b);                                     /* last joined first, then by name */
int book_muted(const social_book *b, u64 id, const char *name);
void book_mute(social_book *b, u64 id, const char *name, int on);

/* --- chat --- */
typedef enum talk_kind { TALK_ALL, TALK_CREW, TALK_NEWS /* from the server or the game, no speaker */ } talk_kind;
typedef struct chat_line { char name[PLAYER_NAME], text[CHAT_TEXT]; u8 kind, mine; float time; } chat_line;
typedef struct chat_log { chat_line lines[CHAT_LINES]; u32 total; } chat_log;
int chat_add(chat_log *l, talk_kind kind, const char *name, const char *text, int mine, float now);  /* cleans both. 0 when nothing was left */
const chat_line *chat_back(const chat_log *l, u32 back);            /* 0 the newest. 0 beyond the oldest */
/* Who is speaking, for the faces: a line lasts as long as it takes to say it */
typedef struct talkers { float until[128]; } talkers;               /* by player slot, seconds on the clock of `now` */
void talk_said(talkers *t, u32 who, const char *text, float now);
float talk_left(const talkers *t, u32 who, float now);              /* seconds, 0 silent */
/* A line that came in: to the log and to the speaker's face, unless he is muted. id and name: who the server says he is.
 * 0 when it is not to be shown */
int chat_hear(chat_log *l, talkers *t, const social_book *b, talk_kind kind, u32 who, u64 id, const char *name, const char *text, int mine, float now);
/* So many lines at once, then one every so often. The server has the last word; this saves the player from hearing it */
typedef struct chat_rate { float tokens, last; } chat_rate;
enum { CHAT_BURST = 5 };
#define CHAT_EVERY 2.0f                                             /* seconds */
void chat_rate_reset(chat_rate *r, float now);
float chat_rate_wait(chat_rate *r, float now);                      /* seconds until the next line may go, 0 now */
int chat_rate_take(chat_rate *r, float now);

/* --- when it does not work --- */
typedef struct failure { const char *title, *what, *todo; } failure;
enum { FAIL_LOCAL = -1 };                                           /* never got as far as the network */
failure failure_of(int reason, int was_playing);                    /* reason: a net_reason or FAIL_LOCAL */
void fingerprint(const u8 key[SERVER_KEY], char line1[40], char line2[40]);   /* the whole key, in groups to read aloud */
