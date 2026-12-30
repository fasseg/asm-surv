/* An automated playthrough: from an empty bag to the repaired climate station, through sim_tick and its commands only.
 *
 * Shortcuts, all of them:
 *  - Teleporting instead of walking. The walk is charged to the clock at WALK_SPEED with DETOUR on top.
 *  - cheats.god and cheats.no_ai: no hunger, wounds or fights, these have their own tests.
 *  - A private stash array stands in for storage chests. It only ever holds what was moved out of the bag, at the base.
 *  - Creatures to hunt are put in front of the bot with creature_spawn. Searching and chasing are charged to the clock.
 *  - Time passes by calling sim_tick in a loop.
 * Nothing is given, unlocked or built for free, and no other state is written.
 *
 * The times are a lower bound for a player: the bot knows where every node and container is (not what is inside),
 * plans without mistakes, and never eats, sleeps, fights back or flees.
 *
 * Three seeds run in parallel processes, because some modules keep static caches.
 * PLAY_ALL=1    afterwards research everything and craft every recipe
 * PLAY_SEED=n   only this seed      PLAY_LOG=1    say what is being done
 * PLAY_PARTS=n  stop after the n-th part of the station
 *
 * tests/test_online_play.c builds this file with PLAY_ONLINE: the same bot, but every held control and every command
 * leaves through a client and reaches the world through a server, and the world it reads is the server's. */
#define link posix_link             /* sim.h has its own */
#include <unistd.h>
#undef link
#include "sim/sim.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>

#define WALK_SPEED 4.5f            /* m/s, walking and sprinting mixed */
#define DETOUR 1.25f
#define HANDLING 0.7f              /* seconds to move one stack or click one button */
#define CHASE 30.0f                /* seconds of stalking per animal */
#define INSIGHT_WORTH 10.0f        /* seconds of work one point of insight is taken to cost */
#define INF 1e12f
enum { STASH = 2048, KIT = TOOL_KIND_COUNT, DEPTH = 256, COLS = 5, ROWS = 4 };
enum { ANY, NOW };                 /* cost with research still to do, or with what is known already */
typedef enum act { ACT_GATHER, ACT_WALK, ACT_HAND, ACT_STATION, ACT_HUNT, ACT_LOOT, ACT_HANDLE, ACT_BUILD, ACT_COUNT } act;
static const char *const act_names[ACT_COUNT] = { "gathering", "walking", "hand crafting", "waiting at stations", "hunting", "looting", "handling", "building" };

static const content *C;
static sim *S;
static sim_input IN;
static item_stack stash[STASH];
static int logging;

/* The clock */
static double extra;               /* seconds charged without ticking */
static act doing;
static double spent[ACT_COUNT], item_time[MAX_ITEMS];
static int focus[DEPTH], focus_n;  /* items being obtained, innermost last */

/* What the planner knows */
static float cost[2][MAX_ITEMS], travel[MAX_NODE_DEFS];
static int mode, dirty;
static int reserved[MAX_ITEMS], demand[MAX_ITEMS], built[MAX_PIECES_DEF], loot_left[MAX_LOOT_TABLES];
static u8 busy_piece[MAX_PIECES_DEF], busy_research[MAX_RESEARCH], closure[MAX_RESEARCH][MAX_RESEARCH];
static u8 bad_node[MAX_NODES], bad_loot[MAX_LOOT];

/* What happened */
static u8 crafted[MAX_RECIPES];
static int won, bad_nodes, bad_loots, lost_output, plant_losses, containers_opened, hunted, repairs;
static char last_message[64];
static jmp_buf on_stuck;
static char stuck_why[256];

/* The base: COLS x ROWS modules around `base`, whose y is the floor */
static vec3 base;
static int hall_ready, hall_busy;

static double now_s(void) { return (double)S->tick * (double)SIM_DT + extra; }

__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...) {
    if (!logging) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%7.0f %*s", now_s(), 2 * focus_n, "");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

__attribute__((format(printf, 1, 2))) _Noreturn static void stuck(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(stuck_why, sizeof stuck_why, fmt, ap);
    va_end(ap);
    for (int i = focus_n - 1; i >= 0 && n < (int)sizeof stuck_why - 40; i--) n += snprintf(stuck_why + n, sizeof stuck_why - (size_t)n, " < %s", C->items[focus[i]].id);
    say("STUCK %s", stuck_why);
    longjmp(on_stuck, 1);
}

/* --- time and commands --- */

static void charge(act a, double seconds) {
    extra += seconds;
    spent[a] += seconds;
    if (focus_n) item_time[focus[focus_n - 1]] += seconds;
}

static int refused[16];                 /* by reason: what the checks at the door turned away */
/* What a tick left behind. Whoever ticks more than once per tick_with calls this after each of the others. */
static void after_tick(void) {
    for (int i = 0; i < S->refusal_count; i++) {
        refused[S->refusals[i].reason & 15]++;
        if (getenv("PLAY_LOG")) printf("  refused: command %d, reason %d (%s)\n", S->refusals[i].cmd, S->refusals[i].reason, last_message);
    }
    spent[doing] += (double)SIM_DT;
    if (focus_n) item_time[focus[focus_n - 1]] += (double)SIM_DT;
    for (int i = 0; i < S->event_count; i++) {
        const sim_event *const e = &S->events[i];
        if (e->kind == EV_MESSAGE || e->kind == EV_CRAFT_FAILED) snprintf(last_message, sizeof last_message, "%s", e->text);
        if (e->kind == EV_GAME_WON) won = 1;
        if (e->kind == EV_ITEM_BROKE || e->kind == EV_PIECE_COLLAPSED) dirty = 1;
    }
}
#ifdef PLAY_ONLINE
enum { HALL_FROM = 70 };                                /* on a server nothing is built within 40 m of where people arrive (people.c): the hall stands clear of it */
static void play_start(u64 seed);                       /* sets S */
static void play_tick(const sim_cmd *cmds, int n);      /* returns after the tick that carried out the last of them, with IN held */
static void play_stage(int parts);
static void play_end(void);
#else
enum { HALL_FROM = 6 };
static void play_start(u64 seed) { S = sim_create(C, seed, MAP_REGION, 0); }
static void play_tick(const sim_cmd *cmds, int n) { sim_tick(S, &IN, 1, cmds, n); }
static void play_stage(int parts) { (void)parts; }
static void play_end(void) { sim_destroy(S); }
#endif
static void tick_with(const sim_cmd *cmds, int n) { play_tick(cmds, n); after_tick(); }
static void idle(int ticks) { for (int i = 0; i < ticks; i++) tick_with(0, 0); }
static void order(sim_cmd c) { last_message[0] = 0; tick_with(&c, 1); }
static int saw(event_kind k, u32 *index) {
    for (int i = 0; i < S->event_count; i++)
        if (S->events[i].kind == k) { if (index) *index = S->events[i].index; return 1; }
    return 0;
}

static void put_at(vec3 to) {
    S->players[0].body.pos = to;
    S->players[0].body.vel = v3(0, 0, 0);
    S->players[0].body.grounded = 1;
    S->players[0].fall_speed = 0;
}
static float flat_dist(vec3 a, vec3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static float walk_time(float metres) { return metres * DETOUR / WALK_SPEED; }
static void walk(vec3 to) {
    charge(ACT_WALK, (double)walk_time(flat_dist(S->players[0].body.pos, to)));
    put_at(to);
}
static void aim_at(vec3 target) {
    const vec3 d = v3_norm(v3_sub(target, player_eye(S, 0)));
    IN.yaw = atan2f(-d.x, -d.z);
    IN.pitch = asinf(clampf(d.y, -1, 1));
}
static vec3 land(float x, float z) { return v3(x, terrain_height(S->ground, x, z), z); }

/* --- stock: bag and stash together --- */

static item_stack *stock_slot(int i) { return i < BAG_SLOTS ? &S->players[0].bag[i] : &stash[i - BAG_SLOTS]; }
enum { STOCK = BAG_SLOTS + STASH };

/* One ingredient has to be of one material, so where the material is open the largest group counts. */
static int have(int item) {
    int total = 0, group[MAX_MATERIALS + 1] = { 0 }, best = 0;
    for (int i = 0; i < STOCK; i++) {
        const item_stack *const st = stock_slot(i);
        if (stack_empty(st) || st->item != item) continue;
        total += st->count;
        const int m = st->material == 0xff ? MAX_MATERIALS : st->material;
        best = maxi(best, group[m] += st->count);
    }
    return C->items[item].material == 0xff ? best : total;
}

static float stat_of(const item_stack *st, int stat) { item_stats v; stack_stats(C, st, &v); return v.v[stat]; }
static int tool_stat(int kind) { return kind <= TOOL_HAMMER ? STAT_chop + kind : STAT_cut; }
static int can_be_tool(int item) { return C->items[item].kind == ITEM_TOOL || C->items[item].kind == ITEM_WEAPON; }
static float tool_speed(const item_stack *st, int kind) { return can_be_tool(st->item) && st->durability ? stat_of(st, tool_stat(kind)) * minf(stat_of(st, STAT_rate), 3) : 0; }

static int at_base(void) { return flat_dist(S->players[0].body.pos, base) < 14; }

static void to_stash(int slot) {
    item_stack *const st = &S->players[0].bag[slot];
    if (stack_empty(st)) return;
    charge(ACT_HANDLE, (double)HANDLING);
    if (slots_add(C, stash, STASH, st)) stuck("the stash is full");
}

/* Slots 0..KIT-1 carry the best tool of each kind, everything else goes into the stash. */
static void unload(void) {
    if (!at_base()) stuck("the stash is at the base");
    for (int i = KIT; i < BAG_SLOTS; i++) to_stash(i);
    for (int k = 0; k < KIT; k++) {
        int best = -1;
        float speed = 0;
        for (int i = 0; i < STOCK; i++) {
            const item_stack *const st = stock_slot(i);
            if (stack_empty(st) || (i < k && i < KIT)) continue;
            const float v = tool_speed(st, k);
            if (v > speed * 1.01f) { speed = v; best = i; }
        }
        if (best != k) to_stash(k);
        if (best < 0 || best == k) continue;
        /* Its place may have changed with the line above only if it lay in slot k */
        item_stack *const from = stock_slot(best);
        item_stack one = *from;
        one.count = 1;
        S->players[0].bag[k] = one;
        if (!--from->count) *from = EMPTY_STACK;
    }
    idle(1);                       /* the carried weight is worked out once per tick */
}
static vec3 cell_pos(int i, int j) { return v3(base.x + ((float)i - (COLS - 1) * 0.5f) * 3, base.y, base.z + ((float)j - (ROWS - 1) * 0.5f) * 3); }
static vec3 beside(vec3 pos);
static void stand_before(u32 index);
/* The building site is the base from the start: things are left there before the hall stands */
static void go_base(void) {
    if (!at_base()) walk(beside(v3(base.x, base.y, base.z)));
    unload();
}

/* From the stash to the bag, of one material that satisfies g. Returns 1 when all of it is there. */
static int fetch(int item, int count, const ingredient *g) {
    if (!at_base()) stuck("the stash is at the base");
    int inbag = 0, group[MAX_MATERIALS + 1] = { 0 }, best = -1;
    const int open = C->items[item].material == 0xff;
    for (int i = 0; i < STOCK; i++) {
        const item_stack *const st = stock_slot(i);
        if (stack_empty(st) || st->item != item || (g && !ingredient_matches(C, g, st))) continue;
        const int m = !open || st->material == 0xff ? MAX_MATERIALS : st->material;
        group[m] += st->count;
        if (group[m] >= count && best < 0) best = m;
    }
    if (best < 0) return 0;
    for (int i = 0; i < BAG_SLOTS; i++) {
        const item_stack *const st = &S->players[0].bag[i];
        if (!stack_empty(st) && st->item == item && (!open || best == (st->material == 0xff ? MAX_MATERIALS : st->material))) inbag += st->count;
    }
    for (int i = 0; i < STASH && inbag < count; i++) {
        item_stack *const st = &stash[i];
        if (stack_empty(st) || st->item != item || (open && best != (st->material == 0xff ? MAX_MATERIALS : st->material)) || (g && !ingredient_matches(C, g, st))) continue;
        item_stack part = *st;
        part.count = (u16)mini(st->count, count - inbag);
        const int want = part.count;
        slots_add(C, S->players[0].bag + KIT, BAG_SLOTS - KIT, &part);
        const int moved = want - part.count;
        st->count = (u16)(st->count - moved);
        if (!st->count) *st = EMPTY_STACK;
        inbag += moved;
        charge(ACT_HANDLE, (double)HANDLING);
        if (moved < want) return 0;
    }
    return inbag >= count;
}

/* --- costs: seconds of work per item, from a fixpoint over all sources --- */

typedef struct price { float fixed, each; } price;   /* once, and per piece of the wanted item */
static const price never = { INF, INF };

static int fits(const ingredient *g, int item) {
    const item_def *const it = &C->items[item];
    if (g->item != NONE16) { if (g->item != item) return 0; if (it->material == 0xff) return 1; }
    else if (it->kind != ITEM_MATERIAL || it->material == 0xff) return 0;
    const material_def *const m = &C->materials[it->material];
    return (g->item != NONE16 || m->classes & g->classes) && m->hardness >= g->min_hardness && m->flexibility >= g->min_flexibility &&
           m->conductivity >= g->min_conductivity && m->heat_resist >= g->min_heat_resist && m->insulation >= g->min_insulation;
}

static int in_focus(int item) { for (int i = 0; i < focus_n; i++) if (focus[i] == item) return 1; return 0; }

static float research_cost(int r);
static float piece_cost(int p) {
    const piece_def *const d = &C->pieces[p];
    if (!d->cost_count || busy_piece[p]) return INF;
    float sum = 5 + research_cost(d->research);
    for (int k = 0; k < d->cost_count; k++) sum += (float)d->cost[k].count * cost[mode][d->cost[k].item];
    return minf(sum, INF);
}
static int in_base(u32 dev) { return S->devices[dev].used && S->devices[dev].piece && flat_dist(S->pieces[S->devices[dev].piece].pos, base) < 14; }
static float watts_built(void) {
    float w = 0;
    for (u32 i = 0; i < (u32)S->device_top; i++) if (in_base(i) && S->devices[i].kind == DEVICE_GENERATOR) w += C->pieces[S->pieces[S->devices[i].piece].def].power;
    return w;
}
static int generator_piece(void) { for (int p = 0; p < C->piece_count; p++) if (C->pieces[p].device == DEVICE_GENERATOR) return p; return -1; }

static int station_fits(int p, int kind, int tier, float heat) {
    const piece_def *const d = &C->pieces[p];
    return d->device == DEVICE_STATION && d->station == kind && d->station_tier >= tier && d->max_temperature >= heat;
}
/* The cheapest piece that can do it: 0 when it stands already */
static float station_cost(int kind, int tier, float heat, float watts, int *which) {
    float best = INF;
    for (int p = 0; p < C->piece_count; p++) {
        if (!station_fits(p, kind, tier, heat)) continue;
        float v = built[p] ? 0 : piece_cost(p);
        const float need = watts > 0 || C->pieces[p].power < 0 ? watts - C->pieces[p].power : 0;
        if (need > 0) {
            const int g = generator_piece();
            const float missing = need - watts_built();
            if (missing > 0) v += ceilf(missing / C->pieces[g].power) * piece_cost(g);
        }
        if (v < best) { best = v; if (which) *which = p; }
    }
    return minf(best, INF);
}

static float research_cost(int r) {
    if (r == NONE16 || S->players[0].known[r] == 1) return 0;
    if (mode == NOW || busy_research[r]) return INF;
    float sum = 0;
    int last_era = 0;
    for (int i = 0; i < C->research_count; i++) {
        if (!closure[r][i] || S->players[0].known[i] == 1) continue;
        const research_def *const d = &C->research[i];
        last_era = maxi(last_era, d->era);
        if (S->players[0].known[i] == 2) continue;
        if (!d->blueprint_only) { sum += (float)d->cost * INSIGHT_WORTH; continue; }
        float print = INF;
        for (int k = 0; k < C->item_count; k++) if (C->items[k].teaches == i && C->items[k].kind == ITEM_BLUEPRINT) print = minf(print, cost[mode][k]);
        sum += print;
    }
    if (last_era) {
        /* Without the pieces under construction this would recurse: their research is part of piece_cost */
        float table = INF;
        for (int p = 0; p < C->piece_count; p++) {
            const piece_def *const d = &C->pieces[p];
            if (!station_fits(p, STATION_RESEARCH, last_era, 0)) continue;
            if (built[p]) { table = 0; break; }
            if (d->research != NONE16 && (S->players[0].known[d->research] != 1 && !closure[r][d->research])) continue;
            float v = 0;
            for (int k = 0; k < d->cost_count; k++) v += (float)d->cost[k].count * cost[mode][d->cost[k].item];
            table = minf(table, v);
        }
        if (table >= INF)          /* its own research first */
            for (int p = 0; p < C->piece_count; p++)
                if (station_fits(p, STATION_RESEARCH, last_era, 0) && C->pieces[p].research != NONE16 && C->research[C->pieces[p].research].era < last_era) table = 600;
        sum += table;
    }
    return minf(sum, INF);
}

static float best_input(const ingredient *g, int count, int *which) {
    float best = INF;
    for (int i = 0; i < C->item_count; i++) {
        if (cost[mode][i] >= INF || !fits(g, i)) continue;
        /* What lies in the stash is a little cheaper than what has to be made */
        const float v = cost[mode][i] * (float)count * (which && have(i) - reserved[i] >= count ? 0.5f : 1);
        if (v < best) { best = v; if (which) *which = i; }
        if (g->item != NONE16) break;
    }
    return best;
}

static price recipe_price(int r, int out) {
    const recipe_def *const d = &C->recipes[r];
    price p = { research_cost(d->research), 0 };
    if (p.fixed >= INF) return never;
    if (d->station != STATION_HAND) p.fixed += station_cost(d->station, d->station_tier, d->temperature, d->power, 0);
    if (p.fixed >= INF) return never;
    float sum = d->seconds * (d->temperature > 0 || d->power > 0 ? 1.15f : 1) + 0.2f;
    for (int k = 0; k < d->input_count; k++) sum += best_input(&d->inputs[k], d->inputs[k].count, 0);
    if (sum >= INF) return never;
    int made = 0;
    for (int k = 0; k < d->output_count; k++) if (d->outputs[k].item == out) made += d->outputs[k].count;
    p.each = sum / (float)made;
    return p;
}

/* Cheapest tool of nominal power, or a fixed 0 with one in stock */
static float tool_price(int kind, int min_power, float *speed, int *which) {
    float best = INF, fast = 0;
    for (int i = 0; i < STOCK; i++) {
        const item_stack *const st = stock_slot(i);
        if (stack_empty(st) || !can_be_tool(st->item) || C->items[st->item].stats.v[tool_stat(kind)] <= 0) continue;
        if (stat_of(st, tool_stat(kind)) * 1.15f >= (float)min_power) fast = maxf(fast, tool_speed(st, kind));
    }
    if (fast > 0) { *speed = fast; if (which) *which = -1; return 0; }
    for (int i = 0; i < C->item_count; i++) {
        const float power = C->items[i].stats.v[tool_stat(kind)] * 0.75f;
        if (!can_be_tool(i) || power <= 0 || power < (float)min_power || cost[mode][i] >= best || (which && in_focus(i))) continue;
        best = cost[mode][i];
        *speed = power * C->items[i].stats.v[STAT_rate];
        if (which) *which = i;
    }
    return best;
}

static float node_yield(int n, int item, float scale) {
    const node_def *const d = &C->nodes[n];
    float sum = 0;
    for (size_t k = 0; k < COUNT(d->yield); k++) if (d->yield[k].count && d->yield[k].item == item) sum += (float)d->yield[k].count * (d->pickup ? 1 : d->hp * scale);
    for (size_t k = 0; k < COUNT(d->finish); k++) if (d->finish[k].count && d->finish[k].item == item) sum += (float)d->finish[k].count;
    return sum;
}
typedef struct tool_info { float fixed, speed; } tool_info;
static tool_info node_tool[MAX_NODE_DEFS];
static void refresh_tools(void) {
    for (int n = 0; n < C->node_count; n++) {
        const node_def *const d = &C->nodes[n];
        node_tool[n] = (tool_info){ 0, 1 };
        if (d->pickup) continue;
        node_tool[n].fixed = tool_price(d->tool, d->min_power, &node_tool[n].speed, 0);
        if (node_tool[n].fixed > 0 && !d->min_power) node_tool[n] = (tool_info){ 0, 0.5f };
    }
}
/* Seconds per container of a table: the way to the next few and part of the way home, worked out by refresh() */
static float loot_way[MAX_LOOT_TABLES], home_way[MAX_NODE_DEFS];
static void refresh_ways(void) {
    for (int n = 0; n < C->node_count; n++) home_way[n] = INF;
    for (int i = 0; i < S->layout->node_count; i++) {
        const node_spawn *const at = &S->layout->nodes[i];
        if (!S->nodes[i].gone && !bad_node[i]) home_way[at->type] = minf(home_way[at->type], walk_time(flat_dist(at->pos, base)));
    }
    for (int t = 0; t < C->loot_count; t++) {
        vec3 at = base;
        float way = 0;
        int seen[4], n = 0;
        for (; n < 4; n++) {
            int next = -1;
            float best = INF;
            for (int i = 0; i < S->layout->loot_count; i++) {
                if (S->layout->loot[i].table != t || S->containers[i].looted || bad_loot[i]) continue;
                int known = 0;
                for (int k = 0; k < n; k++) known |= seen[k] == i;
                const float d = flat_dist(S->layout->loot[i].pos, at);
                if (!known && d < best) { best = d; next = i; }
            }
            if (next < 0) break;
            seen[n] = next;
            at = S->layout->loot[next].pos;
            way += best;
        }
        loot_way[t] = n ? walk_time((way + flat_dist(at, base)) / (float)n) + 8 : INF;
    }
}

static price node_price(int n, int item) {
    const node_def *const d = &C->nodes[n];
    const float got = node_yield(n, item, 1);
    if (got <= 0 || home_way[n] >= INF || node_tool[n].fixed >= INF) return never;
    return (price){ node_tool[n].fixed, (travel[n] + 1 + (d->pickup ? 0 : d->hp / node_tool[n].speed)) / got + home_way[n] / 15 };
}

static float loot_yield(int table, int item) {
    const loot_def *const l = &C->loot[table];
    float total = 0, got = 0;
    for (int e = 0; e < l->entry_count; e++) {
        total += l->entries[e].weight;
        if (l->entries[e].item == item) got += l->entries[e].weight * 0.5f * (float)(l->entries[e].min + l->entries[e].max);
    }
    return total > 0 ? got / total * 0.5f * (float)(l->rolls_min + l->rolls_max) : 0;
}
static price loot_price(int table, int item, int count) {
    const float got = loot_yield(table, item);
    /* Containers don't refill: only small wishes */
    if (got <= 0 || loot_left[table] < 1 || (float)count > got * (float)loot_left[table] * 0.3f + 1) return never;
    return (price){ 0, loot_way[table] / got };
}
static price hunt_price(int cr, int item) {
    const creature_def *const d = &C->creatures[cr];
    if (d->loot == NONE16) return never;
    const float got = loot_yield(d->loot, item);
    if (got <= 0) return never;
    /* Armed ones are worth avoiding */
    const float risk = d->mind == MIND_HUMAN || d->mind == MIND_DRONE ? 4 : 1;
    return (price){ 0, risk * (walk_time(500 / sqrtf(maxf(d->density, 0.05f))) + CHASE + 5 + d->hp / 12) / got };
}

/* Pump and purifier at the shore: the third way to clean water besides roots and ice. A bottle takes 5 s to purify */
static u32 plant[3] = { NONE32, NONE32, NONE32 };       /* pieces: generator, pump, purifier */
static int plant_linked;
static vec3 shore;
static int water_item, pump_piece, purifier_piece;
static price water_price(int item) {
    if (item != water_item || shore.y <= 0 || pump_piece < 0 || purifier_piece < 0) return never;
    price p = { 0, 6 + walk_time(2 * flat_dist(shore, base)) / 40 };
    if (plant[2] == NONE32) p.fixed = piece_cost(generator_piece()) + piece_cost(pump_piece) + piece_cost(purifier_piece);
    return p;
}

static void lower(int item, price p, int *changed) {
    const float v = p.fixed + p.each;
    if (v < cost[mode][item] * 0.9999f) { cost[mode][item] = v; *changed = 1; }
}

static void refresh(void) {
    if (!dirty) return;
    dirty = 0;
    memset(built, 0, sizeof built);
    for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used) built[S->pieces[i].def]++;
    memset(loot_left, 0, sizeof loot_left);
    for (int i = 0; i < S->layout->loot_count; i++) if (!S->containers[i].looted && !bad_loot[i]) loot_left[S->layout->loot[i].table]++;
    refresh_ways();
    /* Prices are those of an undisturbed plan. What is under way is left out by choose() */
    u8 bp[MAX_PIECES_DEF], br[MAX_RESEARCH];
    memcpy(bp, busy_piece, sizeof bp); memcpy(br, busy_research, sizeof br);
    memset(busy_piece, 0, sizeof bp); memset(busy_research, 0, sizeof br);
    const int before = mode;
    for (mode = ANY; mode <= NOW; mode++) {
        for (int i = 0; i < C->item_count; i++) cost[mode][i] = INF;
        for (int changed = 1, round = 0; changed && round < 100; round++) {
            changed = 0;
            refresh_tools();
            for (int n = 0; n < C->node_count; n++) {
                const node_def *const d = &C->nodes[n];
                for (int k = 0; k < 7; k++) {
                    const amount a = k < 4 ? d->yield[k] : d->finish[k - 4];
                    if (a.count) lower(a.item, node_price(n, a.item), &changed);
                }
            }
            for (int t = 0; t < C->loot_count; t++)
                for (int e = 0; e < C->loot[t].entry_count; e++) lower(C->loot[t].entries[e].item, loot_price(t, C->loot[t].entries[e].item, 1), &changed);
            for (int k = 0; k < C->creature_count; k++)
                if (C->creatures[k].loot != NONE16)
                    for (int e = 0; e < C->loot[C->creatures[k].loot].entry_count; e++) {
                        const int item = C->loot[C->creatures[k].loot].entries[e].item;
                        lower(item, hunt_price(k, item), &changed);
                    }
            lower(water_item, water_price(water_item), &changed);
            for (int r = 0; r < C->recipe_count; r++)
                for (int k = 0; k < C->recipes[r].output_count; k++) lower(C->recipes[r].outputs[k].item, recipe_price(r, C->recipes[r].outputs[k].item), &changed);
        }
    }
    mode = before;
    refresh_tools();
    memcpy(busy_piece, bp, sizeof bp); memcpy(busy_research, br, sizeof br);
}

/* --- choosing where something comes from --- */

typedef enum source_kind { SRC_NONE, SRC_NODE, SRC_LOOT, SRC_HUNT, SRC_PUMP, SRC_RECIPE } source_kind;
typedef struct source { source_kind kind; int index; float total; } source;

static void offer(source *best, source_kind kind, int index, price p, int count) {
    if (p.fixed >= INF || p.each >= INF) return;
    const float total = p.fixed + p.each * (float)count;
    if (best->kind == SRC_NONE || total < best->total) *best = (source){ kind, index, total };
}

/* A recipe that needs what is already being worked on would go round in circles */
static int circular(int r) {
    const recipe_def *const d = &C->recipes[r];
    for (int k = 0; k < d->input_count; k++) {
        const int item = d->inputs[k].item;
        if (item != NONE16 && in_focus(item) && have(item) - reserved[item] < d->inputs[k].count) return 1;
    }
    return 0;
}

static source choose(int item, int count) {
    refresh();
    source best = { SRC_NONE, 0, 0 };
    for (int n = 0; n < C->node_count; n++) {
        const node_def *const d = &C->nodes[n];
        if (node_yield(n, item, 1) <= 0) continue;
        if (!d->pickup && d->min_power && node_tool[n].fixed > 0) {
            float speed; int which = -1;
            if (tool_price(d->tool, d->min_power, &speed, &which) >= INF) continue;
        }
        offer(&best, SRC_NODE, n, node_price(n, item), count);
    }
    for (int t = 0; t < C->loot_count; t++) offer(&best, SRC_LOOT, t, loot_price(t, item, count), count);
    for (int k = 0; k < C->creature_count; k++) offer(&best, SRC_HUNT, k, hunt_price(k, item), count);
    offer(&best, SRC_PUMP, 0, water_price(item), count);
    for (int r = 0; r < C->recipe_count; r++)
        for (int k = 0; k < C->recipes[r].output_count; k++)
            if (C->recipes[r].outputs[k].item == item && !circular(r)) { offer(&best, SRC_RECIPE, r, recipe_price(r, item), count); break; }
    return best;
}

/* --- doing it --- */

static void need(int item, int count);
static void need_research(int r);
static u32 need_station(int kind, int tier, float heat, float watts);

static const model_def *model_of(int model) { return model < C->model_count ? &C->models[model] : 0; }

/* Stands so that a ray from the eye meets the body. Returns 0 when there is no such place. */
static int face_body(body_kind kind, u32 owner, vec3 pos, float yaw, float scale, int model, float reach, int by_floor) {
    static const box herb = { { 0, 0.25f, 0 }, { 0.1f, 0.1f, 0.1f } };    /* these have no boxes */
    const model_def *const m = model_of(model);
    if (!m) return 0;
    for (int b = 0; b < clampi(m->box_count, 1, 4); b++) {
        const box *const x = m->box_count ? &C->boxes[m->box_first + b] : &herb;
        vec3 mid = v3_add(pos, yaw_rotate(v3_mul(x->center, m->box_count ? scale : 1), yaw));
        const float half = x->half.y * scale, wide = m->box_count ? minf(x->half.x, x->half.z) * scale : 0;
        if (m->box_count) mid.y = clampf(pos.y + 1.1f, mid.y - half * 0.6f, mid.y + half * 0.6f);
        for (int k = 0; k < 64; k++) {
            const float a = (float)k * (PI_F / 8), r = 0.45f + wide + 0.35f * (float)(k / 16);
            vec3 at = land(mid.x + r * sinf(a), mid.z + r * cosf(a));
            if (by_floor || at.y < pos.y - 1) {
                ray_hit h;
                if (!phys_raycast(S->phys, v3(at.x, pos.y + 1.2f, at.z), v3(0, -1, 0), 2.5f, BODY_SOLID, PHYS_NONE, &h)) continue;
                at = v3_add(h.pos, v3(0, 0.02f, 0));
            }
            u32 hit[1];
            if (phys_sphere(S->phys, v3_add(at, v3(0, 0.95f, 0)), 0.38f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), hit, 1)) continue;
            const vec3 eye = v3_add(at, v3(0, 1.65f, 0)), dir = v3_norm(v3_sub(mid, eye));
            ray_hit h;
            const int blocked = phys_raycast(S->phys, eye, dir, reach - 0.1f, BODY_SOLID, PHYS_NONE, &h);
            if (m->box_count ? !blocked || h.kind != kind || h.owner != owner : v3_dist(eye, mid) > reach) continue;
            walk(at);
            for (int t = 0; t < 3; t++) { aim_at(mid); idle(1); }
            if (S->players[0].target.kind == kind && S->players[0].target.index == owner) return 1;
        }
    }
    return 0;
}

static void hold(int slot) { if (S->players[0].hotbar != slot) order((sim_cmd){ .kind = CMD_SELECT_HOTBAR, .a = (u32)slot }); }

static int bag_count(int item) { return slots_count(S->players[0].bag, BAG_SLOTS, item); }
static int bag_full(void) {
    int free_slots = 0;
    for (int i = 0; i < BAG_SLOTS; i++) free_slots += stack_empty(&S->players[0].bag[i]);
    return free_slots < 4 || S->players[0].carry_weight > S->players[0].carry_max;
}
/* What a tree or a rock gives beyond what one can carry lies there: no use working on with no room for one more */
static int no_room(int item) { return bag_full() || S->players[0].carry_max - S->players[0].carry_weight < C->items[item].stats.v[STAT_weight]; }

/* The usable tool in the bag for a node: slot, -1 for bare hands, -2 for none */
static int kit_slot(const node_def *d) {
    int best = d->min_power ? -2 : -1;
    float speed = 0;
    for (int i = 0; i < HOTBAR; i++) {
        const item_stack *const st = &S->players[0].bag[i];
        if (stack_empty(st) || !can_be_tool(st->item) || stat_of(st, tool_stat(d->tool)) * 1.15f < (float)d->min_power) continue;
        const float v = tool_speed(st, d->tool);
        if (v > speed) { speed = v; best = i; }
    }
    return best;
}

/* A slot to punch with. Food in the hand can't hit */
static int bare_hand(void) {
    for (int i = 0; i < HOTBAR; i++) if (stack_empty(&S->players[0].bag[i]) || (C->items[S->players[0].bag[i].item].kind != ITEM_CONSUMABLE && !can_be_tool(S->players[0].bag[i].item))) return i;
    stuck("both hands full of food");
}

static int take_node(u32 n) {
    const node_spawn *const at = &S->layout->nodes[n];
    const node_def *const d = &C->nodes[at->type];
    const int slot = d->pickup ? 0 : kit_slot(d);
    if (slot == -2) return 0;
    float reach = 3.2f;
    if (!d->pickup) {
        hold(slot < 0 ? bare_hand() : slot);
        reach = slot < 0 ? 1.7f : maxf(stat_of(&S->players[0].bag[slot], STAT_reach), 1.7f);
    }
    if (!face_body(BODY_NODE, n, at->pos, at->yaw, at->scale, d->model, reach, 0)) { bad_node[n] = 1; bad_nodes++; say("node %s cannot be faced, %.1f m high", d->id, (double)at->pos.y); return 0; }
    if (d->pickup) { order((sim_cmd){ .kind = CMD_INTERACT }); idle(20); }
    else {
        IN.attack = 1;
        for (int t = 0; t < 90 * SIM_HZ && !S->nodes[n].gone; t++) {
            tick_with(0, 0);
            if (slot >= 0 && stack_empty(&S->players[0].bag[slot])) break;    /* worn out */
        }
        IN.attack = 0;
        idle(2);
    }
    if (S->nodes[n].gone) return 1;
    if (slot < 0 || !stack_empty(&S->players[0].bag[slot])) { bad_node[n] = 1; bad_nodes++; say("node %s: %s", d->id, last_message); }
    return 0;
}

static void gather(int item, int count, int type) {
    const node_def *const d = &C->nodes[type];
    if (!d->pickup && kit_slot(d) < 0) {
        float speed; int which = -1;
        go_base();
        if (kit_slot(d) == -2) {
            tool_price(d->tool, d->min_power, &speed, &which);
            if (which < 0) stuck("no tool for %s", d->id);
            need(which, 1);
            dirty = 1;
            go_base();
            if (kit_slot(d) == -2) stuck("%s is no good for %s", C->items[which].id, d->id);
        }
    }
    if (no_room(item)) go_base();
    doing = ACT_GATHER;
    const int target = mode == NOW ? count : maxi(count, demand[item]), before = bag_count(item);
    while (bag_count(item) - before < target && !no_room(item)) {
        int best = -1;
        float score = INF;
        for (int i = 0; i < S->layout->node_count; i++) {
            if (S->nodes[i].gone || bad_node[i]) continue;
            const node_spawn *const at = &S->layout->nodes[i];
            const node_def *const nd = &C->nodes[at->type];
            const float got = node_yield(at->type, item, at->scale);
            if (got <= 0 || (at->type != type && !nd->pickup && kit_slot(nd) < 0)) continue;
            const float v = (walk_time(flat_dist(at->pos, S->players[0].body.pos)) + 1 + (nd->pickup ? 0 : nd->hp * at->scale / node_tool[at->type].speed)) / minf(got, (float)(target + before - bag_count(item)));
            if (v < score) { score = v; best = i; }
        }
        if (best < 0) stuck("no %s left", d->id);
        if (!take_node((u32)best) && !d->pickup && kit_slot(d) == -2) { dirty = 1; break; }
    }
    demand[item] = maxi(0, demand[item] - (bag_count(item) - before));
}

/* --- containers --- */

static void empty_open(int slots) {
    sim_cmd cmds[CONTAINER_SLOTS];
    int n = 0;
    for (int i = 0; i < slots; i++) {
        const item_stack *const st = slot_ptr(S, 0, 200u + (u32)i);
        if (st && !stack_empty(st)) cmds[n++] = (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200u + (u32)i };
    }
    if (n) tick_with(cmds, n);
    charge(ACT_HANDLE, (double)HANDLING * (n + 1));
    order((sim_cmd){ .kind = CMD_CLOSE });
}

static void loot_for(int item) {
    if (bag_full()) go_base();
    int best = -1;
    float score = 0;
    for (int i = 0; i < S->layout->loot_count; i++) {
        if (S->containers[i].looted || bad_loot[i]) continue;
        const float v = loot_yield(S->layout->loot[i].table, item) / (walk_time(flat_dist(S->layout->loot[i].pos, S->players[0].body.pos)) + 6);
        if (v > score) { score = v; best = i; }
    }
    if (best < 0) stuck("no container left with %s", C->items[item].id);
    doing = ACT_LOOT;
    dirty = 1;
    const loot_spawn *const at = &S->layout->loot[best];
    if (!face_body(BODY_LOOT, (u32)best, at->pos, at->yaw, 1, C->loot[at->table].model, 3.2f, 1)) { bad_loot[best] = 1; bad_loots++; return; }
    order((sim_cmd){ .kind = CMD_INTERACT });
    if (S->players[0].open_container != (u32)best) { bad_loot[best] = 1; bad_loots++; return; }
    containers_opened++;
    empty_open(S->containers[best].slots);
}

/* --- hunting --- */

static vec3 clearing(vec3 around) {
    for (int i = 0; i < 4000; i++) {
        const float r = 4 + 0.8f * sqrtf((float)i) * 2, a = (float)i * 2.399963f;
        const vec3 at = land(around.x + r * cosf(a), around.z + r * sinf(a));
        u32 hit[1];
        if (at.y < SEA_LEVEL + 1.5f || terrain_normal(S->ground, at.x, at.z).y < 0.95f || fabsf(at.x) > WORLD_HALF - 50 || fabsf(at.z) > WORLD_HALF - 50) continue;
        if (flat_dist(at, base) < 16) continue;
        if (!phys_sphere(S->phys, v3_add(at, v3(0, 1, 0)), 3, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), hit, 1)) return at;
    }
    stuck("no clearing");
}

static void hunt(int kind) {
    if (bag_full()) go_base();
    const creature_def *const d = &C->creatures[kind];
    doing = ACT_HUNT;
    charge(ACT_WALK, (double)walk_time(500 / sqrtf(maxf(d->density, 0.05f))));
    charge(ACT_HUNT, (double)CHASE);
    const vec3 at = clearing(S->players[0].body.pos);
    put_at(at);
    int weapon = -1;
    float power = 0;
    for (int i = 0; i < HOTBAR; i++) {
        const item_stack *const st = &S->players[0].bag[i];
        if (stack_empty(st) || !can_be_tool(st->item) || C->items[st->item].attack != ATTACK_MELEE) continue;
        const float v = stat_of(st, STAT_damage) * stat_of(st, STAT_rate);
        if (v > power) { power = v; weapon = i; }
    }
    if (weapon < 0) weapon = bare_hand();
    hold(weapon);
    vec3 prey = land(at.x, at.z - 1.1f - d->radius);
    if (d->flying) prey.y += 1;
    const int i = creature_spawn(S, kind, prey, 0);
    if (i < 0) stuck("no room for a %s", d->id);
    IN.attack = 1;
    for (int t = 0; t < 180 * SIM_HZ && S->creatures[i].mode != CM_DEAD; t++) {
        aim_at(v3_add(prey, v3(0, d->height * 0.5f, 0)));
        tick_with(0, 0);
    }
    IN.attack = 0;
    if (S->creatures[i].mode != CM_DEAD) stuck("the %s does not die: %.0f hp left, weapon %s, %.1f m away", d->id, (double)S->creatures[i].hp, stack_empty(&S->players[0].bag[weapon]) ? "none" : C->items[S->players[0].bag[weapon].item].id, (double)v3_dist(S->players[0].body.pos, S->creatures[i].body.pos));
    hunted++;
    idle(60);
    if (v3_dist(S->creatures[i].body.pos, S->players[0].body.pos) > 2.2f) walk(beside(S->creatures[i].body.pos));     /* drones drift away */
    aim_at(v3_add(S->creatures[i].body.pos, v3(0, 0.2f, 0)));
    idle(2);
    order((sim_cmd){ .kind = CMD_INTERACT });
    if (S->players[0].open_container >= MAX_CONTAINERS || S->containers[S->players[0].open_container].kind != 2) { say("%s: corpse not opened, target %d", d->id, S->players[0].target.kind); return; }
    empty_open(S->containers[S->players[0].open_container].slots);
}

/* --- building --- */

static int near_free(vec3 at, float r, float a, vec3 *out) {
    vec3 p = v3(at.x + r * sinf(a), 0, at.z + r * cosf(a));
    p.y = terrain_height(S->ground, p.x, p.z);
    if (flat_dist(p, base) < 14) {
        ray_hit h;
        const float top = base.y + 1.5f;
        if (top > p.y && phys_raycast(S->phys, v3(p.x, top, p.z), v3(0, -1, 0), top - p.y + 0.5f, BODY_SOLID, PHYS_NONE, &h)) p.y = h.pos.y + 0.02f;
        if (p.y > base.y + 0.5f) return 0;
    }
    u32 hit[1];
    if (phys_sphere(S->phys, v3_add(p, v3(0, 0.95f, 0)), 0.38f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), hit, 1)) return 0;
    *out = p;
    return 1;
}

/* One piece at an exact place, from wherever one can stand. Returns its index or NONE32. */
static u32 build_at(int def, vec3 pos, float yaw) {
    doing = ACT_BUILD;
    for (int k = 0; k < 24; k++) {
        vec3 stand;
        if (!near_free(v3(pos.x, 0, pos.z), 2.4f + 1.2f * (float)(k / 8), (float)k * (PI_F / 4), &stand)) continue;
        put_at(stand);
        order((sim_cmd){ .kind = CMD_BUILD, .a = (u32)def, .pos = pos, .yaw = yaw });
        u32 index;
        if (saw(EV_PIECE_PLACED, &index)) { dirty = 1; charge(ACT_BUILD, 2); return index; }
        /* The bot does not aim, it only stands somewhere near: from some places the spot is behind a wall */
        if (strcmp(last_message, "You are in the way") && strcmp(last_message, "Too far away") && strcmp(last_message, "You can't see that from here")) return NONE32;
    }
    return NONE32;
}

static int find_piece(const char *id) { const int p = content_find_piece(C, id); if (p < 0) stuck("no piece %s", id); return p; }

static float site_y;
static int site_ok(float x, float z) {
    float lo = 1e9f, hi = -1e9f;
    for (float u = -COLS * 1.5f; u <= COLS * 1.5f; u += 1.5f)
        for (float v = -ROWS * 1.5f; v <= ROWS * 1.5f; v += 1.5f) {
            const float h = terrain_height(S->ground, x + u, z + v);
            lo = minf(lo, h); hi = maxf(hi, h);
        }
    if (hi - lo > 1.3f || lo < SEA_LEVEL + 3) return 0;
    const box space = { { 0, 1.5f, 0 }, { COLS * 1.5f + 0.5f, 3, ROWS * 1.5f + 0.5f } };
    u32 hit[1];
    if (phys_overlap(S->phys, v3(x, lo, z), 0, &space, 1, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), 0, hit, 1)) return 0;
    site_y = hi + 0.1f;
    return 1;
}

typedef struct plan_piece { int def; vec3 pos; float yaw; } plan_piece;
static plan_piece hall[128];
static int hall_n;

static void need_all(const amount *list, int n);

static void need_materials_for(const int *want) {
    amount list[16];
    int n = 0;
    for (int i = 0; i < C->item_count && n < 16; i++) if (want[i]) list[n++] = (amount){ (u16)i, (u16)want[i] };
    need_all(list, n);
}

/* Puts up whatever is missing of the hall: at first everything, later what the weather took */
static void raise_hall(void) {
    for (int first = 0; first < hall_n;) {
        /* As many pieces as fit into the bag */
        int want[MAX_ITEMS] = { 0 }, last = first, weight = 0;
        for (; last < hall_n && weight < 12; last++, weight++)
            for (int k = 0; k < C->pieces[hall[last].def].cost_count; k++) want[C->pieces[hall[last].def].cost[k].item] += C->pieces[hall[last].def].cost[k].count;
        need_materials_for(want);
        if (flat_dist(S->players[0].body.pos, base) > 14) walk(v3(base.x, base.y, base.z));
        for (int i = 0; i < C->item_count; i++) if (want[i] && !fetch(i, want[i], 0)) stuck("hall: %d %s do not fit into the bag", want[i], C->items[i].id);
        for (int i = first; i < last; i++)
            if (build_at(hall[i].def, hall[i].pos, hall[i].yaw) == NONE32) stuck("hall piece %s: %s", C->pieces[hall[i].def].id, last_message);
        first = last;
    }
}

static void plan_hall(void) {
    const vec3 from = S->players[0].spawn;
    int found = 0;
    for (int i = 0; i < 20000 && !found; i++) {
        const float r = HALL_FROM + 3 * sqrtf((float)i), a = (float)i * 2.399963f;
        const vec3 at = land(from.x + r * cosf(a), from.z + r * sinf(a));
        if (fabsf(at.x) > WORLD_HALF - 60 || fabsf(at.z) > WORLD_HALF - 60) continue;
        if (site_ok(at.x, at.z)) { base = v3(at.x, site_y, at.z); found = 1; }
    }
    if (!found) stuck("nowhere to build");
    const int foundation = find_piece("foundation_wood"), wall = find_piece("wall_wood"), roof = find_piece("floor_wood");
    for (int j = 0; j < ROWS; j++) for (int i = 0; i < COLS; i++) hall[hall_n++] = (plan_piece){ foundation, cell_pos(i, j), 0 };
    for (int i = 0; i < COLS; i++) for (int k = 0; k < 2; k++)
        hall[hall_n++] = (plan_piece){ i == COLS / 2 && k ? find_piece("doorway_wood") : wall, v3_add(cell_pos(i, k ? ROWS - 1 : 0), v3(0, 0, k ? 1.5f : -1.5f)), 0 };
    for (int j = 0; j < ROWS; j++) for (int k = 0; k < 2; k++) hall[hall_n++] = (plan_piece){ wall, v3_add(cell_pos(k ? COLS - 1 : 0, j), v3(k ? 1.5f : -1.5f, 0, 0)), PI_F / 2 };
    for (int ring = 0; ring < 3; ring++)       /* from the walls inwards */
        for (int j = 0; j < ROWS; j++) for (int i = 0; i < COLS; i++)
            if (mini(mini(i, COLS - 1 - i), mini(j, ROWS - 1 - j)) == ring) hall[hall_n++] = (plan_piece){ roof, v3_add(cell_pos(i, j), v3(0, 3, 0)), 0 };
}

static void need_hall(void) {
    if (hall_ready || hall_busy) return;
    hall_busy = 1;
    say("hall at %.0f %.0f, %.0f m from the start", (double)base.x, (double)base.z, (double)flat_dist(base, S->players[0].spawn));
    raise_hall();
    hall_ready = 1;
    hall_busy = 0;
    unload();
}

static vec3 half_size(int def, float *cx, float *cz) {
    const model_def *const m = model_of(C->pieces[def].model);
    vec3 lo = v3(-0.2f, 0, -0.2f), hi = v3(0.2f, 0.3f, 0.2f);
    for (int b = 0; m && b < m->box_count; b++) {
        const box *const x = &C->boxes[m->box_first + b];
        lo = v3(minf(lo.x, x->center.x - x->half.x), 0, minf(lo.z, x->center.z - x->half.z));
        hi = v3(maxf(hi.x, x->center.x + x->half.x), 0, maxf(hi.z, x->center.z + x->half.z));
    }
    *cx = (lo.x + hi.x) / 2; *cz = (lo.z + hi.z) / 2;
    return v3((hi.x - lo.x) / 2, 0, (hi.z - lo.z) / 2);
}

/* On the hall's floor with room to walk around it */
static u32 place_prop(int def) {
    float cx, cz;
    const vec3 half = half_size(def, &cx, &cz);
    const float w = COLS * 1.5f - 0.2f, d = ROWS * 1.5f - 0.2f;
    for (float gap = 0.45f; gap >= 0; gap -= 0.15f)
        for (float z = -d + half.z; z <= d - half.z; z += 0.25f)
            for (float x = -w + half.x; x <= w - half.x; x += 0.25f) {
                int hit = 0;
                for (int i = 0; i < S->piece_top && !hit; i++) {
                    if (!S->pieces[i].used || C->pieces[S->pieces[i].def].shape != SHAPE_PROP) continue;
                    float ox, oz;
                    const vec3 o = half_size(S->pieces[i].def, &ox, &oz), p = S->pieces[i].pos;
                    hit = fabsf(p.x + ox - base.x - x) < o.x + half.x + gap && fabsf(p.z + oz - base.z - z) < o.z + half.z + gap;
                }
                if (hit) continue;
                const u32 made = build_at(def, v3(base.x + x - cx, base.y, base.z + z - cz), 0);
                if (made != NONE32) return made;
            }
    return NONE32;
}

static int powered(const piece_def *d) { return d->power != 0; }
static void link_all(void) {
    u32 hub = NONE32;
    for (u32 i = 0; i < (u32)S->device_top && hub == NONE32; i++) if (in_base(i) && S->devices[i].kind == DEVICE_GENERATOR) hub = i;
    if (hub == NONE32) return;
    for (u32 i = 0; i < (u32)S->device_top; i++) {
        if (!in_base(i) || i == hub || !powered(&C->pieces[S->pieces[S->devices[i].piece].def])) continue;
        int linked = 0;
        for (int k = 0; k < S->link_top; k++) linked |= S->links[k].used && S->links[k].kind == LINK_POWER && (S->links[k].a == i || S->links[k].b == i);
        if (linked) continue;
        stand_before(S->devices[i].piece);       /* the wire goes to what is under the crosshair */
        order((sim_cmd){ .kind = CMD_LINK, .a = hub, .b = i, .n = LINK_POWER });
        if (!saw(EV_LINKED, 0)) stuck("link: %s", last_message);
        charge(ACT_BUILD, 3);
    }
}

static u32 need_piece(int def) {
    need_hall();
    const piece_def *const d = &C->pieces[def];
    busy_piece[def]++;
    if (d->research != NONE16) need_research(d->research);
    say("build %s", d->id);
    need_all(d->cost, d->cost_count);
    go_base();
    for (int k = 0; k < d->cost_count; k++) if (!fetch(d->cost[k].item, d->cost[k].count, 0)) stuck("%s: cannot carry its cost", d->id);
    const u32 made = place_prop(def);
    if (made == NONE32) stuck("%s: no place for it (%s)", d->id, last_message);
    busy_piece[def]--;
    dirty = 1;
    link_all();
    go_base();
    return made;
}

/* --- stations --- */

static vec3 beside(vec3 pos) {
    vec3 at;
    for (int k = 0; k < 48; k++) if (near_free(pos, 1.0f + 0.4f * (float)(k / 8), (float)k * (PI_F / 4), &at)) return at;
    return cell_pos(COLS / 2, ROWS / 2);
}

/* A player uses what they see, and nothing through a wall. The bot has no eyes and never aims, so it asks where
 * it could stand with a free line to the thing, as somebody would who walks around a machine to get at it. */
static int seen_from(vec3 stand, u32 index) {
    const phys_body *const b = phys_get(S->phys, S->pieces[index].body);
    if (!b || !b->box_count) return 1;
    const vec3 eye = v3_add(stand, v3_sub(player_eye(S, 0), S->players[0].body.pos));
    for (int i = 0; i < 9; i++) {                /* its middle and its corners, a little inside */
        const box *const x = &b->boxes[0];
        const vec3 o = i ? v3((i - 1) & 1 ? 0.8f : -0.8f, (i - 1) & 2 ? 0.8f : -0.8f, (i - 1) & 4 ? 0.8f : -0.8f) : v3(0, 0, 0);
        const vec3 local = v3((x->center.x + x->half.x * o.x) * b->scale, (x->center.y + x->half.y * o.y) * b->scale, (x->center.z + x->half.z * o.z) * b->scale);
        const vec3 d = v3_sub(v3_add(b->pos, yaw_rotate(local, b->yaw)), eye);
        const float l = v3_len(d);
        ray_hit h;
        if (l < 0.3f || !phys_raycast(S->phys, eye, v3_mul(d, 1 / l), l + 0.05f, BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE), PHYS_NONE, &h) || h.body == S->pieces[index].body) return 1;
    }
    return 0;
}
static void stand_before(u32 index) {
    const vec3 pos = S->pieces[index].pos, me = S->players[0].body.pos;
    if (v3_dist(me, pos) < 3.5f && seen_from(me, index)) return;
    vec3 at;
    for (int k = 0; k < 16 * 13; k++)
        if (near_free(pos, 1.0f + 0.4f * (float)(k / 16), (float)k * (PI_F / 8), &at) && seen_from(at, index)) { walk(at); return; }
    walk(beside(pos));
}

static u32 find_station(int kind, int tier, float heat) {
    u32 best = NONE32;
    for (u32 i = 0; i < (u32)S->device_top; i++) {
        if (!S->devices[i].used || S->devices[i].kind != DEVICE_STATION || !station_fits(S->pieces[S->devices[i].piece].def, kind, tier, heat)) continue;
        if (best == NONE32 || C->pieces[S->pieces[S->devices[i].piece].def].station_tier > C->pieces[S->pieces[S->devices[best].piece].def].station_tier) best = i;
    }
    return best;
}

static u32 need_station(int kind, int tier, float heat, float watts) {
    u32 dev;
    for (int round = 0; (dev = find_station(kind, tier, heat)) == NONE32; round++) {
        int which = -1;
        refresh();
        if (round > 2 || station_cost(kind, tier, heat, watts, &which) >= INF || which < 0) stuck("no way to a %s of tier %d", station_names[kind], tier);
        need_piece(which);
    }
    const float draw = watts - C->pieces[S->pieces[S->devices[dev].piece].def].power;
    if (watts > 0 || C->pieces[S->pieces[S->devices[dev].piece].def].power < 0)
        for (refresh(); watts_built() < draw; refresh()) need_piece(generator_piece());
    return dev;
}

static void open_piece(u32 index) {
    stand_before(index);
    order((sim_cmd){ .kind = CMD_USE_PIECE, .a = index });
    if (S->players[0].open_device != S->pieces[index].device) stuck("cannot open %s: %s", C->pieces[S->pieces[index].def].id, last_message);
    charge(ACT_HANDLE, (double)HANDLING);
}

/* Enough to burn for `seconds`, leaving a margin for heating up */
static void need_fuel(u32 dev, float seconds) {
    const device *const d = &S->devices[dev];
    if (d->container == NONE16) return;
    const container *const bin = &S->containers[d->container];
    float left = d->fuel;
    for (int i = 0; i < bin->slots; i++) if (!stack_empty(&bin->slot[i]) && C->items[bin->slot[i].item].fuel < 3600) left += C->items[bin->slot[i].item].fuel * (float)bin->slot[i].count;
    if (left >= seconds) return;
    refresh();
    int best = -1;
    float cheapest = INF;
    for (int i = 0; i < C->item_count; i++) {
        const float f = C->items[i].fuel;
        if (f < 20 || f >= 3600 || C->items[i].kind != ITEM_MATERIAL || cost[NOW][i] >= INF || in_focus(i)) continue;
        if (cost[NOW][i] / f < cheapest) { cheapest = cost[NOW][i] / f; best = i; }
    }
    if (best < 0) stuck("nothing to burn");
    const int n = mini((int)ceilf((seconds - left) / C->items[best].fuel), C->items[best].stack_max);
    need(best, n);
    go_base();
    if (!fetch(best, n, 0)) stuck("cannot carry fuel");
    open_piece(d->piece);
    for (int i = KIT; i < BAG_SLOTS; i++) if (!stack_empty(&S->players[0].bag[i]) && S->players[0].bag[i].item == best) order((sim_cmd){ .kind = CMD_QUICK_MOVE, .a = (u32)i });
    order((sim_cmd){ .kind = CMD_CLOSE });
    if (at_base()) unload();
}

static void pick_up_drops(void) {
    for (int i = 0; i < MAX_DROPS; i++) {
        if (!S->drops[i].used || flat_dist(S->drops[i].pos, base) > 14) continue;
        put_at(beside(S->drops[i].pos));
        for (int k = 0; k < 3 && S->drops[i].used; k++) { aim_at(v3_add(S->drops[i].pos, v3(0, 0.1f, 0))); idle(1); order((sim_cmd){ .kind = CMD_INTERACT }); }
        order((sim_cmd){ .kind = CMD_CLOSE });
    }
}

/* Takes the products out of a station and leaves its fuel */
static void collect(u32 dev, const recipe_def *r) {
    const device *const d = &S->devices[dev];
    if (d->container != NONE16) {
        open_piece(d->piece);
        const container *const bin = &S->containers[d->container];
        for (int i = 0; i < bin->slots; i++) {
            int product = 0;
            for (int k = 0; k < r->output_count; k++) product |= !stack_empty(&bin->slot[i]) && bin->slot[i].item == r->outputs[k].item;
            if (product) order((sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200u + (u32)i });
        }
        order((sim_cmd){ .kind = CMD_CLOSE });
    }
    pick_up_drops();
}

/* --- water --- */

static void find_shore(void) {
    water_item = content_find_item(C, "clean_water");
    pump_piece = purifier_piece = -1;
    for (int p = 0; p < C->piece_count; p++) {
        if (C->pieces[p].device == DEVICE_PUMP) pump_piece = p;
        if (C->pieces[p].device == DEVICE_PURIFIER) purifier_piece = p;
    }
    for (int i = 0; i < 60000 && shore.y <= 0; i++) {
        const float r = 8 * sqrtf((float)i), a = (float)i * 2.399963f;
        const vec3 at = land(base.x + r * cosf(a), base.z + r * sinf(a));
        if (fabsf(at.x) > WORLD_HALF - 60 || fabsf(at.z) > WORLD_HALF - 60 || at.y < 0.5f || at.y > 2.5f || terrain_normal(S->ground, at.x, at.z).y < 0.96f) continue;
        u32 hit[1];
        if (phys_sphere(S->phys, v3_add(at, v3(0, 1, 0)), 5, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), hit, 1)) continue;
        for (int k = 0; k < 8; k++) if (land(at.x + 5.9f * cosf((float)k * PI_F / 4), at.z + 5.9f * sinf((float)k * PI_F / 4)).y < -0.3f) shore = at;
    }
}

/* Nothing shelters the plant, so the weather wears it down until a part is gone */
static void check_plant(void) {
    static const int kinds[3] = { DEVICE_GENERATOR, DEVICE_PUMP, DEVICE_PURIFIER };
    for (int k = 0; k < 3; k++) {
        if (plant[k] == NONE32) continue;
        const piece *const p = &S->pieces[plant[k]];
        if (p->used && p->device < MAX_DEVICES && S->devices[p->device].used && S->devices[p->device].kind == kinds[k] && flat_dist(p->pos, shore) < 6) continue;
        say("the plant at the shore has lost part %d", k);
        plant[k] = NONE32;
        plant_linked = 0;
        plant_losses++;
    }
}

static void build_plant(void) {
    const int defs[3] = { generator_piece(), pump_piece, purifier_piece };
    for (int k = 0; k < 3; k++) {
        if (plant[k] != NONE32) continue;
        const piece_def *const d = &C->pieces[defs[k]];
        if (d->research != NONE16) need_research(d->research);
        need_all(d->cost, d->cost_count);
        go_base();
        for (int i = 0; i < d->cost_count; i++) if (!fetch(d->cost[i].item, d->cost[i].count, 0)) stuck("%s: cannot carry its cost", d->id);
        walk(shore);
        for (int i = 0; i < 40 && plant[k] == NONE32; i++) {
            const float r = k == 1 ? 0.3f * (float)(i / 8) : 2.6f + 0.4f * (float)(i / 8), a = (float)i * (PI_F / 4);
            plant[k] = build_at(defs[k], land(shore.x + r * cosf(a), shore.z + r * sinf(a)), 0);
        }
        if (plant[k] == NONE32) stuck("%s at the shore: %s", d->id, last_message);
    }
    check_plant();
    if (plant[0] == NONE32 || plant[1] == NONE32 || plant[2] == NONE32) return;
    const u32 dev[3] = { S->pieces[plant[0]].device, S->pieces[plant[1]].device, S->pieces[plant[2]].device };
    const sim_cmd links[3] = { { .kind = CMD_LINK, .a = dev[0], .b = dev[1], .n = LINK_POWER }, { .kind = CMD_LINK, .a = dev[0], .b = dev[2], .n = LINK_POWER }, { .kind = CMD_LINK, .a = dev[1], .b = dev[2], .n = LINK_WATER } };
    for (int k = 0; k < 3; k++) { stand_before(S->devices[links[k].b].piece); order(links[k]); if (!saw(EV_LINKED, 0) && strcmp(last_message, "Already linked")) stuck("link at the shore: %s", last_message); }
    plant_linked = 1;
}

static void pump_water(int count) {
    check_plant();
    for (int i = 0; i < 4 && !plant_linked; i++) { build_plant(); check_plant(); }      /* the first part may be gone before the last one stands */
    if (!plant_linked) stuck("the plant at the shore does not last");
    need_fuel(S->pieces[plant[0]].device, 0.3f * (float)count * 6 + 120);
    check_plant();
    if (!plant_linked) return;
    if (bag_full()) go_base();
    walk(beside(S->pieces[plant[2]].pos));
    doing = ACT_STATION;
    const int before = bag_count(water_item);
    const container *const bin = &S->containers[S->devices[S->pieces[plant[2]].device].container];
    for (int t = 0; bag_count(water_item) - before < count && !bag_full(); t++) {
        if (t > 200) stuck("the purifier gives no water: stored %.1f, power %.2f, pump %.2f", (double)S->devices[S->pieces[plant[2]].device].water_stored,
                           (double)S->devices[S->pieces[plant[2]].device].satisfied, (double)S->devices[S->pieces[plant[1]].device].timer);
        idle(10 * SIM_HZ);
        if (slots_count(bin->slot, bin->slots, water_item) < 2) continue;
        t = 0;
        open_piece(plant[2]);
        for (int i = 0; i < bin->slots; i++) if (!stack_empty(&bin->slot[i])) order((sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200u + (u32)i });
        order((sim_cmd){ .kind = CMD_CLOSE });
    }
    demand[water_item] = maxi(0, demand[water_item] - (bag_count(water_item) - before));
    say("pumped %d water", bag_count(water_item) - before);
}

/* --- crafting --- */

static void need_all(const amount *list, int n);

static int stacks_for(int item, int count) { return (count + C->items[item].stack_max - 1) / maxi(C->items[item].stack_max, 1); }

static void need_all(const amount *list, int n) {
    int by_cost[16];
    refresh();
    for (int i = 0; i < n; i++) {               /* the difficult ones first */
        int k = i;
        for (; k && cost[mode][list[by_cost[k - 1]].item] < cost[mode][list[i].item]; k--) by_cost[k] = by_cost[k - 1];
        by_cost[k] = i;
    }
    for (int k = 0; k < n; k++) {
        const amount a = list[by_cost[k]];
        need(a.item, a.count);
        reserved[a.item] += a.count;
    }
    for (int k = 0; k < n; k++) reserved[list[k].item] -= list[k].count;
}

static void repair_base(void);

static void make(int r, int batch) {
    const recipe_def *const d = &C->recipes[r];
    if (d->research != NONE16) need_research(d->research);
    const u32 dev = d->station == STATION_HAND ? NONE32 : need_station(d->station, d->station_tier, d->temperature, d->power);
    int pick[6];
    batch = clampi(batch, 1, 99);
    refresh();
    for (int k = 0; k < d->input_count; k++) {
        pick[k] = -1;
        best_input(&d->inputs[k], d->inputs[k].count * batch, &pick[k]);
        if (pick[k] < 0) stuck("recipe %s: input %d has no source", d->id, k + 1);
    }
    for (;; batch--) {                          /* as much as fits into the bag */
        int stacks = 0;
        for (int k = 0; k < d->input_count; k++) stacks += stacks_for(pick[k], d->inputs[k].count * batch) + 1;
        if (batch == 1 || stacks <= 28) break;
    }
    amount list[6];
    for (int k = 0; k < d->input_count; k++) list[k] = (amount){ (u16)pick[k], (u16)(d->inputs[k].count * batch) };
    need_all(list, d->input_count);
    const float work = d->seconds * (float)batch;
    if (dev != NONE32) {
        for (int k = 0; k < d->input_count; k++) reserved[pick[k]] += list[k].count;
        const piece_def *const at = &C->pieces[S->pieces[S->devices[dev].piece].def];
        if (at->max_temperature > 0 && at->power >= 0) need_fuel(dev, work + 90);
        if (at->power < 0 || d->power > 0)
            for (u32 i = 0; i < (u32)S->device_top; i++)
                if (in_base(i) && S->devices[i].kind == DEVICE_GENERATOR) need_fuel(i, minf(1, 1.1f * (d->power - at->power) / watts_built()) * (work * 1.1f + 90) + 30);
        for (int k = 0; k < d->input_count; k++) reserved[pick[k]] -= list[k].count;
    }
    go_base();
    for (int k = 0; k < d->input_count; k++) {
        /* Two inputs may be the same item */
        int same = 0;
        for (int j = 0; j < k; j++) same += pick[j] == pick[k] ? list[j].count : 0;
        if (!fetch(pick[k], list[k].count + same, &d->inputs[k])) { say("%s: %s went missing", d->id, C->items[pick[k]].id); return; }
    }
    say("%s x%d", d->id, batch);
    /* As a player does: step up to the station and open it. Nobody works at a bench through a wall */
    if (dev != NONE32) open_piece(S->devices[dev].piece);
    doing = dev == NONE32 ? ACT_HAND : ACT_STATION;
    int before[3] = { 0 };
    for (int k = 0; k < d->output_count; k++) for (int i = 0; i < STOCK; i++) if (!stack_empty(stock_slot(i)) && stock_slot(i)->item == d->outputs[k].item) before[k] += stock_slot(i)->count;
    charge(ACT_HANDLE, (double)HANDLING);
    order((sim_cmd){ .kind = CMD_CRAFT, .a = (u32)r, .n = (u32)batch, .b = dev, .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } });
    const int started = dev == NONE32 ? S->players[0].craft[0].count : S->devices[dev].queue[0].count;
    if (started != batch) stuck("recipe %s: started %d of %d: %s", d->id, started, batch, last_message);
    const int limit = (int)((work * 1.5f + 300) * SIM_HZ);
    int t = 0;
    for (; t < limit; t++) {
        if (dev == NONE32 ? !S->players[0].craft[0].count : !S->devices[dev].queue[0].count) break;
        tick_with(0, 0);
        if (dev != NONE32 && t % (20 * SIM_HZ) == 0 && t) {   /* full boxes would spill */
            const container *const bin = S->devices[dev].container == NONE16 ? 0 : &S->containers[S->devices[dev].container];
            int spaces = 0;
            for (int i = 0; bin && i < bin->slots; i++) spaces += stack_empty(&bin->slot[i]);
            if (!spaces) { collect(dev, d); put_at(beside(S->pieces[S->devices[dev].piece].pos)); doing = ACT_STATION; }
        }
    }
    if (t == limit) {
        const device *const v = &S->devices[dev == NONE32 ? 0 : dev];
        stuck("recipe %s does not finish: %.0f degrees, fuel %.0f, power %.2f, active %d, starved %d", d->id, (double)v->temperature, (double)v->fuel, (double)v->satisfied, v->active, v->starved);
    }
    if (dev != NONE32) {
        if (C->pieces[S->pieces[S->devices[dev].piece].def].max_temperature > 0 && S->pieces[S->devices[dev].piece].on) { stand_before(S->devices[dev].piece); order((sim_cmd){ .kind = CMD_TOGGLE_DEVICE, .a = dev }); }   /* put the fire out */
        collect(dev, d);
    }
    idle(1);
    for (int k = 0; k < d->output_count; k++) {
        int after = 0;
        for (int i = 0; i < STOCK; i++) if (!stack_empty(stock_slot(i)) && stock_slot(i)->item == d->outputs[k].item) after += stock_slot(i)->count;
        if (after - before[k] < batch * d->outputs[k].count) { lost_output++; say("LOST %s: got %d of %d %s", d->id, after - before[k], batch * d->outputs[k].count, C->items[d->outputs[k].item].id); }
        demand[d->outputs[k].item] = maxi(0, demand[d->outputs[k].item] - (after - before[k]));
    }
    crafted[r] = 1;
    dirty |= can_be_tool(d->outputs[0].item);
    if (dev != NONE32) unload();
    repair_base();
}

/* --- research --- */

/* The kit is not for sale */
static int spare(int item) {
    int kit = 0;
    for (int i = 0; i < KIT; i++) kit += !stack_empty(&S->players[0].bag[i]) && S->players[0].bag[i].item == item && can_be_tool(item);
    return have(item) - reserved[item] - kit;
}

static void study(int item) {
    for (int i = BAG_SLOTS - 1; i >= 0; i--) {     /* a new tool may have gone straight into the kit */
        if (stack_empty(&S->players[0].bag[i]) || S->players[0].bag[i].item != item) continue;
        order((sim_cmd){ .kind = CMD_DISMANTLE, .a = (u32)i });
        charge(ACT_HANDLE, (double)HANDLING);
        break;
    }
    if (!S->players[0].studied[item]) stuck("%s cannot be studied: %s", C->items[item].id, last_message);
    dirty |= can_be_tool(item);
}

static void need_insight(int points) {
    const int before = mode;
    mode = NOW;
    while ((int)S->players[0].insight < points) {
        refresh();
        int best = -1;
        float score = 0;
        for (int i = 0; i < C->item_count; i++) {
            const item_def *const it = &C->items[i];
            if (!it->insight || S->players[0].studied[i] || !strncmp(it->id, "climate_part", 12) || in_focus(i)) continue;
            const float worth = spare(i) > 0 ? minf(cost[NOW][i], 60) : cost[NOW][i];
            if (worth >= INF) continue;
            const float v = (float)it->insight / (worth + 3);
            if (v > score) { score = v; best = i; }
        }
        if (best < 0) stuck("%d insight of %d and nothing left to study", S->players[0].insight, points);
        const int kit = have(best) - reserved[best] - spare(best);
        need(best, 1 + kit);
        go_base();
        if (!fetch(best, 1, 0)) stuck("%s is not there to be studied", C->items[best].id);
        study(best);
        unload();
    }
    mode = before;
}

static void need_research(int r) {
    if (S->players[0].known[r] == 1) return;
    const research_def *const d = &C->research[r];
    if (busy_research[r]) stuck("research %s needs itself", d->id);
    busy_research[r] = 1;
    for (int k = 0; k < d->prereq_count; k++) need_research(d->prereqs[k]);
    if (d->blueprint_only && S->players[0].known[r] != 2) {
        int print = -1;
        for (int i = 0; i < C->item_count; i++) if (C->items[i].kind == ITEM_BLUEPRINT && C->items[i].teaches == r) print = i;
        if (print < 0) stuck("no blueprint for %s", d->id);
        need(print, 1);
        go_base();
        if (!fetch(print, 1, 0)) stuck("blueprint %s is gone", d->id);
        for (int i = KIT; i < BAG_SLOTS; i++) if (!stack_empty(&S->players[0].bag[i]) && S->players[0].bag[i].item == print) { order((sim_cmd){ .kind = CMD_USE_ITEM, .a = (u32)i }); break; }
        if (S->players[0].known[r] != 2) stuck("blueprint %s: %s", d->id, last_message);
    }
    const u32 desk = d->era == ERA_STONE ? NONE32 : need_station(STATION_RESEARCH, d->era, 0, 0);
    if (S->players[0].known[r] != 2) need_insight(d->cost);
    if (desk != NONE32) {
        const int electric = C->pieces[S->pieces[S->devices[desk].piece].def].power < 0;
        if (electric) for (u32 i = 0; i < (u32)S->device_top; i++) if (in_base(i) && S->devices[i].kind == DEVICE_GENERATOR) need_fuel(i, 60);
        go_base();
        open_piece(S->devices[desk].piece);
        if (electric) idle(60);
    }
    order((sim_cmd){ .kind = CMD_RESEARCH, .a = (u32)r });
    if (S->players[0].known[r] != 1) stuck("research %s: %s", d->id, last_message);
    order((sim_cmd){ .kind = CMD_CLOSE });
    say("researched %s, %u insight left", d->id, S->players[0].insight);
    busy_research[r] = 0;
    dirty = 1;
}

/* --- the solver --- */

static void need(int item, int count) {
    if (focus_n >= DEPTH) stuck("too deep");
    int tries = 0, last = -1;
    while (have(item) - reserved[item] < count) {
        const int short_of = count + reserved[item] - have(item);
        tries = have(item) > last ? 0 : tries + 1;
        last = have(item);
        if (tries > (C->items[item].kind == ITEM_BLUEPRINT ? 400 : 60)) stuck("%d %s: no progress", count, C->items[item].id);
        const source from = choose(item, short_of);
        if (from.kind == SRC_NONE) stuck("%d %s: no source", count, C->items[item].id);
        focus[focus_n++] = item;
        switch (from.kind) {
        case SRC_NODE: gather(item, short_of, from.index); break;
        case SRC_LOOT: loot_for(item); break;
        case SRC_HUNT: hunt(from.index); break;
        case SRC_PUMP: pump_water(maxi(short_of, mode == NOW ? 0 : mini(demand[item], 60))); break;
        default: {
            int made = 0;
            for (int k = 0; k < C->recipes[from.index].output_count; k++) if (C->recipes[from.index].outputs[k].item == item) made = C->recipes[from.index].outputs[k].count;
            const int want = mode == NOW || C->items[item].kind != ITEM_MATERIAL ? short_of : maxi(short_of, mini(demand[item], 40));
            make(from.index, (want + made - 1) / made);
        }
        }
        focus_n--;
    }
}

/* Works out everything a goal will take, so that gathering trips are worth the way */
static int virtual_stock[MAX_ITEMS], virtual_piece[MAX_PIECES_DEF];
static void foresee(int item, int count, int depth) {
    const int stock = mini(virtual_stock[item], count);
    virtual_stock[item] -= stock;
    count -= stock;
    if (!count || depth > 24) return;
    demand[item] += count;
    const source from = choose(item, count);
    if (from.kind != SRC_RECIPE) return;
    const recipe_def *const d = &C->recipes[from.index];
    int made = 0, station = -1;
    for (int k = 0; k < d->output_count; k++) if (d->outputs[k].item == item) made = d->outputs[k].count;
    const int batch = (count + made - 1) / made;
    virtual_stock[item] += batch * made - count;
    focus[focus_n++] = item;
    if (d->station != STATION_HAND) station_cost(d->station, d->station_tier, d->temperature, d->power, &station);
    if (station >= 0 && !built[station] && !virtual_piece[station]++)
        for (int k = 0; k < C->pieces[station].cost_count; k++) foresee(C->pieces[station].cost[k].item, C->pieces[station].cost[k].count, depth + 1);
    for (int k = 0; k < d->input_count; k++) {
        int pick = -1;
        best_input(&d->inputs[k], d->inputs[k].count * batch, &pick);
        if (pick >= 0) foresee(pick, d->inputs[k].count * batch, depth + 1);
    }
    focus_n--;
}
static void plan_for(int item, int count) {
    memset(demand, 0, sizeof demand);
    memset(virtual_piece, 0, sizeof virtual_piece);
    refresh();
    for (int i = 0; i < C->item_count; i++) virtual_stock[i] = have(i);
    foresee(item, count, 0);
}

/* Once a day, and only between jobs */
static void repair_base(void) {
    static double next = 2 * (double)DAY_SECONDS;
    static int inside;
    if (inside || !hall_ready || now_s() < next) return;
    inside = 1;
    next = now_s() + (double)DAY_SECONDS;
    for (int i = 0; i < hall_n; i++) {
        int found = -1;
        for (int k = 0; k < S->piece_top && found < 0; k++) if (S->pieces[k].used && S->pieces[k].def == hall[i].def && v3_dist(S->pieces[k].pos, hall[i].pos) < 0.1f) found = k;
        const piece_def *const d = &C->pieces[hall[i].def];
        if (found >= 0 && S->pieces[found].hp > d->hp * 0.6f) continue;
        need_all(d->cost, d->cost_count);
        go_base();
        for (int k = 0; k < d->cost_count; k++) if (!fetch(d->cost[k].item, d->cost[k].count, 0)) stuck("repair: %s", C->items[d->cost[k].item].id);
        repairs++;
        if (found < 0) { if (build_at(d - C->pieces, hall[i].pos, hall[i].yaw) == NONE32) stuck("rebuilding %s: %s", d->id, last_message); }
        else {
            put_at(beside(v3(hall[i].pos.x, 0, hall[i].pos.z)));
            stand_before((u32)found);
            order((sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = (u32)found });
            if (S->pieces[found].hp < d->hp) stuck("repairing %s: %s", d->id, last_message);
        }
        unload();
    }
    inside = 0;
}

/* Better tools and bags where they pay: what a player would do between two goals */
static void improve(void) {
    static const float budget = 900;
    for (int k = 0; k < TOOL_WIRE; k++) {
        refresh();
        float speed = 0;
        for (int i = 0; i < STOCK; i++) if (!stack_empty(stock_slot(i))) speed = maxf(speed, tool_speed(stock_slot(i), k));
        int best = -1;
        for (int i = 0; i < C->item_count; i++) {
            const item_stats *const v = &C->items[i].stats;
            const float s = v->v[tool_stat(k)] * minf(v->v[STAT_rate], 3) * 0.85f;
            if (can_be_tool(i) && s > speed * 1.3f && cost[ANY][i] < budget) { speed = s; best = i; }
        }
        if (best >= 0) { need(best, 1); dirty = 1; go_base(); }
    }
    refresh();
    const item_stack *const worn = &S->players[0].worn[WEAR_BACK];
    float carry = stack_empty(worn) ? 0 : stat_of(worn, STAT_carry);
    int best = -1;
    for (int i = 0; i < C->item_count; i++)
        if (C->items[i].kind == ITEM_WEARABLE && C->items[i].wear == WEAR_BACK && C->items[i].stats.v[STAT_carry] > carry && cost[ANY][i] < budget) { carry = C->items[i].stats.v[STAT_carry]; best = i; }
    if (best < 0) return;
    need(best, 1);
    go_base();
    if (!fetch(best, 1, 0)) stuck("the pack is gone");
    for (int i = KIT; i < BAG_SLOTS; i++) if (!stack_empty(&S->players[0].bag[i]) && S->players[0].bag[i].item == best) { order((sim_cmd){ .kind = CMD_USE_ITEM, .a = (u32)i }); break; }
    if (S->players[0].worn[WEAR_BACK].item != best) stuck("the pack cannot be worn: %s", last_message);
    unload();
}

static void install(int stage, int part) {
    go_base();
    if (!fetch(part, 1, 0)) stuck("part %d is gone", stage + 1);
    doing = ACT_BUILD;
    const piece *const core = &S->pieces[0];
    if (C->pieces[core->def].device != DEVICE_CLIMATE_CORE) stuck("piece 0 is not the core");
    if (face_body(BODY_PIECE, 0, core->pos, core->yaw, 1, C->pieces[core->def].model, 3.2f, 1)) order((sim_cmd){ .kind = CMD_INTERACT });
    if (S->climate_stage != stage + 1) stuck("the core does not take part %d: %s", stage + 1, last_message);
}

/* --- the report --- */

typedef struct moment { double total, act[ACT_COUNT]; u32 tick; } moment;
static moment moments[8];
static int moment_n;
static void remember(void) { moments[moment_n].total = now_s(); moments[moment_n].tick = (u32)S->tick; memcpy(moments[moment_n++].act, spent, sizeof spent); }
static double hands(const moment *m) { return m->total - m->act[ACT_STATION]; }

static int parts = 5;               /* how many are wanted. Not a local of play(): nothing for setjmp to lose */
static void report(u64 seed, double real) {
    const double total = moments[moment_n - 1].total;
    printf("seed %llu: %s after %.1f h of play, %.1f game days (%.1f h of it simulated, %.0f s real)\n", (unsigned long long)seed,
           won && S->climate_stage == 5 ? "climate station repaired" : parts < 5 && S->climate_stage == parts ? "stopped as asked" : "NOT finished", total / 3600, total / (double)DAY_SECONDS, (double)S->tick / SIM_HZ / 3600, real);
    static const char *const names[] = { "part 1, stone", "part 2, scrap", "part 3, industrial", "part 4, electronic", "part 5, fusion", "everything else" };
    for (int i = 1; i < moment_n; i++) {
        const double all = moments[i].total - moments[i - 1].total, own = hands(&moments[i]) - hands(&moments[i - 1]);
        printf("  %-20s %6.1f min, %5.1f by hand, %5.1f waiting at stations\n", names[i - 1], all / 60, own / 60, (all - own) / 60);
    }
    printf("  time:");
    for (int i = 0; i < ACT_COUNT; i++) printf(" %s %.0f%%%s", act_names[i], 100 * spent[i] / now_s(), i + 1 < ACT_COUNT ? "," : "\n");
    const moment *const end = &moments[mini(moment_n - 1, 5)];
    printf("  a human needs roughly %.1f h (working while stations run) to %.1f h (waiting for each)\n", maxf((float)hands(end), (float)end->act[ACT_STATION]) / 3600, end->total / 3600);
    printf("  most time went into:");
    for (int k = 0; k < 12; k++) {
        int best = 0;
        for (int i = 1; i < C->item_count; i++) if (item_time[i] > item_time[best]) best = i;
        printf(" %s %.0f min%s", C->items[best].id, item_time[best] / 60, k < 11 ? "," : "\n");
        item_time[best] = -1;
    }
    int recipes = 0, research = 0, studied = 0;
    for (int i = 0; i < C->recipe_count; i++) recipes += crafted[i];
    for (int i = 0; i < C->research_count; i++) research += S->players[0].known[i] == 1;
    for (int i = 0; i < C->item_count; i++) studied += S->players[0].studied[i];
    printf("  recipes %d/%d, research %d/%d, items studied %d, containers opened %d, hunted %d, nodes %u, pieces built %u, base repairs %d\n", recipes, C->recipe_count, research, C->research_count,
           studied, containers_opened, hunted, S->players[0].stats.harvested, S->players[0].stats.built, repairs);
    printf("  refused at the door:");
    for (int i = 1; i < 16; i++) if (refused[i]) printf(" reason %d x%d", i, refused[i]);
    printf("\n");
    if (plant_losses) printf("  parts of the water plant lost to the weather: %d\n", plant_losses);
    if (bad_nodes || bad_loots || lost_output) printf("  out of reach: %d nodes, %d containers. Batches with products missing: %d\n", bad_nodes, bad_loots, lost_output);
}

static void forget_plans(void) {
    focus_n = 0;
    hall_busy = 0;
    mode = ANY;
    dirty = 1;
    IN.attack = 0;
    memset(reserved, 0, sizeof reserved);
    memset(demand, 0, sizeof demand);
    memset(busy_piece, 0, sizeof busy_piece);
    memset(busy_research, 0, sizeof busy_research);
}

static int play_rest(void) {
    static int failed;
    static volatile int i;
    for (i = 0; i < C->research_count + C->recipe_count; i++) {
        const int r = i - C->research_count;
        if (setjmp(on_stuck)) { failed++; printf("  not done: %s: %s\n", r < 0 ? C->research[i].id : C->recipes[r].id, stuck_why); forget_plans(); continue; }
        if (r < 0) need_research(i);
        else if (!crafted[r]) make(r, 1);
        if (r >= 0 && !crafted[r]) make(r, 1);
    }
    return failed;
}

static int play(u64 seed) {
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    logging = getenv("PLAY_LOG") != 0;
    play_start(seed);
    S->players[0].cheats.god = S->cheats.no_ai = 1;
    for (int i = 0; i < STASH; i++) stash[i] = EMPTY_STACK;
    int counts[MAX_NODE_DEFS] = { 0 };
    for (int i = 0; i < S->layout->node_count; i++) counts[S->layout->nodes[i].type]++;
    for (int n = 0; n < C->node_count; n++) travel[n] = counts[n] ? walk_time(0.5f * sqrtf(4 * WORLD_HALF * WORLD_HALF / (float)counts[n])) : INF;
    for (int i = 0; i < C->research_count; i++) closure[i][i] = 1;
    for (int round = 0; round < C->research_count; round++)
        for (int i = 0; i < C->research_count; i++)
            for (int k = 0; k < C->research[i].prereq_count; k++)
                for (int j = 0; j < C->research_count; j++) closure[i][j] |= closure[C->research[i].prereqs[k]][j];
    dirty = 1;
    idle(30);
    remember();
    plan_hall();
    find_shore();
    int failed = 0;
    parts = getenv("PLAY_PARTS") ? clampi(atoi(getenv("PLAY_PARTS")), 1, 5) : 5;
    if (setjmp(on_stuck)) { failed = 1; printf("seed %llu: stuck at stage %d: %s\n", (unsigned long long)seed, S->climate_stage, stuck_why); }
    else {
        for (int stage = 0; stage < parts; stage++) {
            char id[32];
            snprintf(id, sizeof id, "climate_part_%d", stage + 1);
            const int part = content_find_item(C, id);
            if (stage) improve();
            plan_for(part, 1);
            need(part, 1);
            install(stage, part);
            remember();
            say("=== part %d installed", stage + 1);
            play_stage(stage + 1);
        }
        if (parts == 5 && !won) { failed = 1; printf("seed %llu: five parts, but no EV_GAME_WON\n", (unsigned long long)seed); }
    }
    if (!failed && getenv("PLAY_ALL")) { failed = play_rest(); remember(); }
    else if (failed) remember();
    clock_gettime(CLOCK_MONOTONIC, &t1);
    report(seed, (double)(t1.tv_sec - t0.tv_sec) + 1e-9 * (double)(t1.tv_nsec - t0.tv_nsec));
    play_end();
    return failed != 0;
}

#ifndef PLAY_ONLINE
int main(void) {
    static content c;
    if (content_load(&c, "common/data")) { printf("%s\n", c.error); return 1; }
    C = &c;
    static const u64 seeds[] = { 1, 7, 42 };
    if (getenv("PLAY_SEED")) return play(strtoull(getenv("PLAY_SEED"), 0, 10));
    pid_t pids[COUNT(seeds)];
    for (size_t i = 0; i < COUNT(seeds); i++) {
        fflush(stdout);
        pids[i] = fork();
        if (pids[i] < 0) { perror("fork"); return 1; }
        if (pids[i]) continue;
        static char text[1 << 16];
        setvbuf(stdout, text, _IOFBF, sizeof text);     /* one report at a time */
        exit(play(seeds[i]));
    }
    int failed = 0;
    for (size_t i = 0; i < COUNT(seeds); i++) {
        int status = 0;
        waitpid(pids[i], &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status)) { failed++; printf("seed %llu failed\n", (unsigned long long)seeds[i]); }
    }
    printf("play: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
#endif
