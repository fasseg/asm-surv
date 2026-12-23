/* How far the first steps (hud.c) were taken, kept per world and player: what a player did is done, also when the world
 * they come back to does not show it. Online that is always so far away from their base. */
#include "ui/screens.h"
#include <stdio.h>

enum { WORLDS = 64 };
typedef struct lesson { u64 world; int step; } lesson;
static lesson kept[WORLDS]; static int count;                /* the one played last first */
static char file[576];
static u64 server;                                           /* 0: a game of one's own */
static u64 world; static int looked;

void lessons_init(const char *path) {
    snprintf(file, sizeof file, "%s", path);
    FILE *const f = fopen(file, "r");
    if (!f) return;
    unsigned long long w; int step;
    while (count < WORLDS && fscanf(f, "%llx %d", &w, &step) == 2) kept[count++] = (lesson){ w, step };
    fclose(f);
}

void lessons_enter(const u8 *server_key) { server = server_key ? hash_bytes(server_key, 32, 1) | 1 : 0; looked = 0; }

static void keep(int step) {
    int i = 0;
    while (i < count && kept[i].world != world) i++;
    if (i == count) { if (step <= 0) return; if (count < WORLDS) count++; else i--; }
    else if (kept[i].step == step) return;
    memmove(kept + 1, kept, sizeof *kept * (size_t)i);
    kept[0] = (lesson){ world, step };
    FILE *const f = fopen(file, "w");
    if (!f) { log_msg("could not write %s", file); return; }
    for (int k = 0; k < count; k++) fprintf(f, "%016llx %d\n", (unsigned long long)kept[k].world, kept[k].step);
    fclose(f);
}

/* Somebody who has done nothing yet is new, whatever this world's name was used for before */
static int is_new(void) { const sim_stats *const t = &me()->stats; return !t->built && !t->crafted && !t->harvested && !t->kills && !t->deaths && t->distance <= 0; }

int lessons_learned(void) {
    if (!looked) {
        const u64 who[3] = { server ? server : hash_str(g.save_name), g.s->seed, server ? app_own_look() : 0 };
        world = hash_bytes(who, sizeof who, 2);
        looked = 1;
        if (is_new()) keep(0);
    }
    for (int i = 0; i < count; i++) if (kept[i].world == world) return kept[i].step;
    return 0;
}

void lessons_learn(int step) { if (step > lessons_learned() && !is_new()) keep(step); }
