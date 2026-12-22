/* Asks servers how they are, for the list in the menu: those the player knows and those in the local network.
 * It has a socket of its own and never tells anybody who the player is. */
#pragma once
#include "app/app.h"
#include "ui/online_data.h"

typedef enum lobby_state { LOBBY_ASKING, LOBBY_THERE, LOBBY_SILENT, LOBBY_NO_NAME } lobby_state;
typedef struct lobby_info {
    lobby_state state;
    char address[ADDRESS_TEXT], name[SERVER_NAME];      /* cleaned */
    u8 key[SERVER_KEY];                                 /* the answer was signed with it */
    int players, slots, password, same_version, same_content;
    float ping_ms;
} lobby_info;

void lobby_frame(int lan);                              /* once a frame while the list is open. lan: also call into the local network */
void lobby_close(void);
const lobby_info *lobby_watch(const char *address);     /* keep an eye on it for as long as this is called every frame. 0: too many */
const lobby_info *lobby_known(const char *address);     /* the last answer, 0 if there is none */
int lobby_lan(lobby_info *out, int max);                /* who answered to the call, by name */
