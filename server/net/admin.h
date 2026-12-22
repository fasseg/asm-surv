/* An admin's console line, carried out on the server's world. The same words as the console of a game of one's own
 * (client/.../app/commands.c): there they change the only world there is, here the one everybody is in. */
#pragma once
#include "sim/sim.h"

/* 0 not a command, 1 done, 2 done and *cmd is to be run as a trusted command of that player. reply: one line */
int admin_run(sim *s, u32 who, const char *line, char *reply, size_t size, sim_cmd *cmd);
