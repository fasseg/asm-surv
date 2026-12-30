#include "net/client.h"
#include <stdio.h>
#include <stdlib.h>

enum { CHAT_KEPT = 32, CASES = 8 };
enum { SAMPLES = 6, DELAY = 6 /* ticks the others are shown in the past: 100 ms */, DELAY_MAX = 14, AHEAD_MAX = 15 /* ticks a body is guessed ahead */,
       INBOX = 256, CLOCK_WINDOW = 4 * SIM_HZ };
#define MOVING 0.3f                 /* m/s */
#define TELEPORT 8.0f               /* metres between two states that nobody walks */

typedef struct sample { u32 tick; vec3 pos, vel; } sample;
typedef struct actor {
    u8 have, count, hits;
    u8 told;                        /* creatures: their health has been said. Until then they count as whole */
    u32 stamp[AG_COUNT], floor;     /* floor: it left with this snapshot, older news of it are void */
    net_actor now;                  /* the newest of every group */
    u32 since;                      /* players: the tick what they do began, in full */
    sample s[SAMPLES];              /* oldest first */
    vec3 pos, vel; float yaw, pitch, health, anim_time;   /* as shown */
    u8 moving, shown, anim_shown;
    u8 lag, lag_goal, spacing;      /* creatures far from everybody are moved every 3rd or 8th tick only: those are shown that much later */
} actor;

struct client {
    client_config cfg;
    host *h; host_conn conn; sim *s;
    client_state state; int reason; char text[CHAN_TEXT], name[PROTO_NAME];
    u64 seed, terrain, layout; world_map map; int gen;
    sim_rules rules;
    u32 me, tick;
    u8 attached, clocked, any_snap, any_body, any_world, god, settled;
    u16 own_parts;
    u64 entered;                            /* the server's tick when we came in, in full */
    own_person self;                        /* what PM_OWN last said of us */
    own_left left;                          /* and where our remains lie */
    own_raid raid;                          /* the raids that concern us: put into the copy's bases every tick */
    own_pipes pipes;                        /* the water network of the device we look at */
    u32 hush;                               /* tenths of a second the server wants silence for, until somebody asked */
    proto_mates mates; u32 mates_tick;      /* where the crew is, and when that was said */
    struct { u64 id; char name[PROTO_NAME]; } ban[CLIENT_BANS]; int ban_count;     /* admins only */
    char (*cases)[PROTO_CASE]; u32 case_in, case_out;
    i32 offset, offset_old, offset_new;     /* server tick minus ours, by the fastest packet of late */
    i32 late, late_old, late_new;           /* and how much later than that the slowest came */
    u32 clock_turn, snap_tick, body_tick, world_tick;
    predict pr;
    player blank;
    actor players[MAX_PLAYERS], creatures[MAX_CREATURES];
    sim_event inbox[INBOX]; int inbox_count;
    u32 shot_tick, shot_seen[MAX_PROJECTILES]; u8 any_shots;   /* our tick when each was last told */
    u8 dev_out[MAX_DEVICES];                /* how each device looks from outside, as last told: see device_outside */
    proto_roster who[MAX_PLAYERS];
    proto_info info;
    proto_chat said[CHAT_KEPT]; u32 said_in, said_out, said_word;     /* lines that came and were not read yet; said_word: the console's own reader */
    client_stats n;
};

client_state client_state_of(const client *cl) { return cl->state; }
u64 client_seed(const client *cl) { return cl->seed; }
world_map client_map(const client *cl) { return cl->map; }
int client_gen(const client *cl) { return cl->gen; }
u32 client_me(const client *cl) { return cl->me; }
int client_settled(const client *cl) { return cl->settled && (cl->own_parts & OWN_BAG); }
int client_reason(const client *cl, const char **text) { if (text) *text = cl->text; return cl->reason; }
const char *client_name(const client *cl, u32 who) { return who < MAX_PLAYERS && cl->who[who].here ? cl->who[who].name : ""; }
const proto_roster *client_player(const client *cl, u32 who) { return who < MAX_PLAYERS && cl->who[who].here ? &cl->who[who] : 0; }
const proto_info *client_info(const client *cl) { return &cl->info; }
int client_chat_next(client *cl, proto_chat *out) {
    if (cl->said_out == cl->said_in) return 0;
    *out = cl->said[cl->said_out++ % CHAT_KEPT];
    return 1;
}
int client_bans(const client *cl, u64 *ids, char (*names)[PROTO_NAME], int max) {
    const int n = mini(cl->ban_count, max);
    for (int i = 0; i < n; i++) { ids[i] = cl->ban[i].id; memcpy(names[i], cl->ban[i].name, PROTO_NAME); }
    return n;
}
int client_case_next(client *cl, char out[PROTO_CASE]) {
    if (cl->case_in == cl->case_out) return 0;
    memcpy(out, cl->cases[cl->case_out++ % CASES], PROTO_CASE);
    return 1;
}
u32 client_hushed(client *cl) { const u32 t = cl->hush; cl->hush = 0; return t; }
int client_left(const client *cl, vec3 *out, int max) {
    const int n = mini((int)cl->left.count, max);
    for (int i = 0; i < n; i++) out[i] = cl->left.pos[i];
    return n;
}
int client_pipes(const client *cl, u32 dev, own_pipes *out) { *out = cl->pipes; return dev != NONE32 && cl->pipes.dev == dev; }
int client_mate(const client *cl, u32 who, vec3 *pos) {
    if (cl->tick - cl->mates_tick > 5 * SIM_HZ) return 0;          /* no news for seconds: we are in no crew any more, or they are gone */
    for (u32 i = 0; i < cl->mates.count; i++) if (cl->mates.slot[i] == who) { *pos = cl->mates.pos[i]; return 1; }
    return 0;
}
int client_word_next(client *cl, proto_chat *out) {
    if (cl->said_in - cl->said_word > CHAT_KEPT) cl->said_word = cl->said_in - CHAT_KEPT;
    while (cl->said_word != cl->said_in) {
        *out = cl->said[cl->said_word++ % CHAT_KEPT];
        if (out->kind == CHAT_SERVER) return 1;
    }
    return 0;
}
host *client_host(client *cl) { return cl->h; }
host_conn client_conn(const client *cl) { return cl->conn; }
const predict *client_predict(const client *cl) { return &cl->pr; }
u32 client_render_tick(const client *cl) { return cl->tick + (u32)cl->offset - (u32)clampi(DELAY + cl->late, DELAY, DELAY_MAX); }
static u32 render_tick(const client *cl) { return cl->tick + (u32)cl->offset - (u32)clampi(DELAY + cl->late, DELAY, DELAY_MAX); }
void client_get_stats(const client *cl, client_stats *out) {
    *out = cl->n;
    out->delay_ticks = (float)clampi(DELAY + cl->late, DELAY, DELAY_MAX);
    for (int i = 0; i < MAX_PLAYERS; i++) out->known_players += cl->players[i].have == AG_ALL;
    for (int i = 0; i < MAX_CREATURES; i++) out->known_creatures += cl->creatures[i].have == AG_ALL;
}
void client_reset_stats(client *cl) { cl->n = (client_stats){ 0 }; cl->pr.steps = cl->pr.corrections = cl->pr.snaps = 0; cl->pr.error_sum = 0; cl->pr.error_max = 0; }
int client_acts(const client *cl, u32 who) { return who < MAX_PLAYERS && cl->players[who].have == AG_ALL && cl->players[who].count ? cl->players[who].now.flags : 0; }
int client_shown(const client *cl, int kind, u32 index, vec3 *pos) {
    const actor *a = kind == NK_PLAYER && index < MAX_PLAYERS ? &cl->players[index] : kind == NK_CREATURE && index < MAX_CREATURES ? &cl->creatures[index] : 0;
    if (!a || a->have != AG_ALL || !a->count) return 0;
    if (pos) *pos = a->pos;
    return 1;
}

static void say(client *cl, int stream, const bitio *b) { if (!b->bad) host_send(cl->h, cl->conn, stream, b->data, (u32)bits_size(b)); }
/* What the keyboard may have slipped in: the other side refuses control characters */
static void clean_line(char *out, size_t cap, const char *in) {
    size_t n = 0;
    for (; *in && n + 1 < cap; in++) if ((u8)*in >= 32 && *in != 127) out[n++] = *in;
    out[n] = 0;
}
int client_say(client *cl, int kind, const char *text) {
    u8 buf[PROTO_CHAT + 16];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_CHAT;
    proto_chat m = { .kind = (u8)clampi(kind, CHAT_ALL, CHAT_CREW) };
    if (cl->state != CL_PLAYING || !text || !text[0]) return -1;
    clean_line(m.text, sizeof m.text, text);
    bits_uint(&b, &type, 0, 255);
    proto_chat_x(&b, &m);
    return b.bad ? -1 : host_send(cl->h, cl->conn, PS_CONTROL, buf, (u32)bits_size(&b));
}
int client_admin(client *cl, const char *line) {
    u8 buf[PROTO_CHAT + 16];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_ADMIN;
    proto_admin m = { 0 };
    if (cl->state != CL_PLAYING || !line || !line[0]) return -1;
    clean_line(m.line, sizeof m.line, line);
    bits_uint(&b, &type, 0, 255);
    proto_admin_x(&b, &m);
    return b.bad ? -1 : host_send(cl->h, cl->conn, PS_CONTROL, buf, (u32)bits_size(&b));
}
static void end(client *cl, int reason, const char *text) {
    cl->state = CL_ENDED; cl->reason = reason;
    snprintf(cl->text, sizeof cl->text, "%s", text && text[0] ? text : net_reason_text(reason));
}

static void ready(client *cl) {
    u8 buf[32];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_READY;
    proto_ready m = { cl->terrain, cl->layout };
    bits_uint(&b, &type, 0, 255);
    proto_ready_x(&b, &m);
    say(cl, PS_CONTROL, &b);
    cl->state = CL_ENTERING;
}
void client_attach_bare(client *cl, u64 land, u64 layout) { cl->terrain = land; cl->layout = layout; cl->attached = 1; if (cl->state == CL_MAKING) ready(cl); }
void client_attach(client *cl, sim *s) {
    cl->s = s;
    if (!s->stock_told && !(s->stock_told = calloc(1, sizeof *s->stock_told))) die("out of memory");
    sim_go_online(s);
    s->rules.pvp = cl->rules.pvp; s->rules.raze = cl->rules.raze; s->rules.decay = cl->rules.decay;
    /* who is who is the server's to say: the world was made with somebody in it, and that is nobody here */
    memset(&s->people[0], 0, sizeof s->people[0]);
    s->people_top = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) s->players[i].person = NOBODY;
    /* What a body nobody told us much about starts from */
    player *const b = &cl->blank;
    *b = s->players[0];
    b->used = b->online = 0;
    client_attach_bare(cl, proto_terrain_hash(s->ground), proto_layout_hash(s->layout));
}

/* --- everybody else: a short row of states, shown a little behind --- */

static void push(actor *a, u32 tick) {
    const sample in = { tick, a->now.pos, a->now.vel };
    if (a->count) {
        const sample last = a->s[a->count - 1];
        if ((i32)(tick - last.tick) <= 0) return;
        /* the shorter of the last two distances, so that one lost packet does not count as a slow rhythm */
        const u32 space = mini((int)(tick - last.tick), 12);
        a->lag_goal = (u8)maxi(mini((int)space, a->spacing ? a->spacing : 12) - PROTO_SNAP_TICKS, 0);
        a->spacing = (u8)space;
        if (v3_dist(last.pos, in.pos) > TELEPORT) a->count = 0;
        else if (tick - last.tick > 2 * PROTO_SNAP_TICKS) {
            /* Silence means nothing changed: it stood (or went on) until just before this state */
            const int still = v3_len(last.vel) < MOVING;
            a->s[a->count - 1] = (sample){ tick - PROTO_SNAP_TICKS, still ? last.pos : v3_mad(in.pos, in.vel, -(float)PROTO_SNAP_TICKS * SIM_DT), still ? last.vel : in.vel };
            if (a->count > 1 && (i32)(a->s[a->count - 1].tick - a->s[a->count - 2].tick) <= 0) a->count--;
        }
    }
    if (a->count == SAMPLES) { memmove(a->s, a->s + 1, sizeof a->s[0] * (SAMPLES - 1)); a->count--; }
    a->s[a->count++] = in;
}

static void place(client *cl, actor *a, u32 at, int kind) {
    if (!a->count) return;
    if (kind == NK_CREATURE) {
        if (cl->tick % 4 == 0 && a->lag != a->lag_goal) a->lag += a->lag < a->lag_goal ? 1 : -1;
        at -= a->lag;
    }
    const sample *last = &a->s[a->count - 1], *first = &a->s[0];
    a->moving = 0;
    if ((i32)(at - last->tick) >= 0) {
        const int ahead = (int)(at - last->tick);
        a->moving = v3_len(last->vel) > MOVING;
        a->pos = a->moving ? v3_mad(last->pos, last->vel, (float)mini(ahead, AHEAD_MAX) * SIM_DT) : last->pos;
        a->vel = a->moving && ahead <= AHEAD_MAX ? last->vel : v3(0, 0, 0);
        if (a->moving && ahead > 0 && kind == NK_PLAYER) { cl->n.gap_ticks++; cl->n.frozen_ticks += ahead > AHEAD_MAX; }
        if (a->moving && ahead > 0 && kind == NK_CREATURE) cl->n.creature_gaps++;
    } else if ((i32)(at - first->tick) <= 0) { a->pos = first->pos; a->vel = first->vel; a->moving = v3_len(first->vel) > MOVING; }
    else for (int i = 0; i + 1 < a->count; i++) {
        const sample *p = &a->s[i], *q = &a->s[i + 1];
        if ((i32)(at - q->tick) >= 0) continue;
        const float t = (float)(at - p->tick) / (float)(q->tick - p->tick);
        a->pos = v3_add(p->pos, v3_mul(v3_sub(q->pos, p->pos), t));
        a->vel = v3_mul(v3_sub(q->pos, p->pos), (float)SIM_HZ / (float)(q->tick - p->tick));
        a->moving = v3_len(a->vel) > MOVING;
        break;
    }
    if (kind == NK_PLAYER) cl->n.shown_ticks += a->moving; else cl->n.creature_ticks += a->moving;
    /* The head turns smoothly to where it was last said to look */
    const float turn = remainderf(a->now.yaw - a->yaw, 2 * PI_F);
    a->yaw = a->shown ? a->yaw + turn * 0.35f : a->now.yaw;
    a->pitch = a->shown ? a->pitch + (a->now.pitch - a->pitch) * 0.35f : a->now.pitch;
    a->shown = 1;
}

static item_stack stack_of(const content *c, u16 item) { return item == NONE16 || item >= c->item_count ? EMPTY_STACK : stack_make(c, item, 1, 50); }

static void show(client *cl) {
    sim *const s = cl->s;
    const u32 at = render_tick(cl);
    int top = (int)cl->me + 1;
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        actor *const a = &cl->players[i];
        if (i == cl->me) continue;
        const int here = a->have == AG_ALL && a->count;
        if (here) place(cl, a, at, NK_PLAYER); else a->shown = 0;
        if (!s) continue;
        player *const p = &s->players[i];
        if (!here) { p->used = p->online = 0; continue; }
        if (!p->used) { const u16 who = p->person; *p = cl->blank; p->person = who; a->health = 100; a->hits = a->now.hits; }      /* who it is may have been told before it came into sight */
        p->used = p->online = 1;
        p->body.pos = a->pos; p->body.vel = a->vel; p->body.grounded = (a->now.flags & ACT_GROUNDED) != 0;
        p->yaw = a->yaw; p->pitch = a->pitch;
        p->crouching = (a->now.flags & ACT_CROUCH) != 0; p->sprinting = (a->now.flags & ACT_SPRINT) != 0; p->in_water = (a->now.flags & ACT_WATER) != 0;
        p->life.dead = (a->now.flags & ACT_DEAD) != 0; p->life.sleeping = (a->now.flags & ACT_ASLEEP) != 0;
        p->look = a->now.look; p->hits = a->now.hits; p->hit_from = a->now.hit_from;
        /* in our count of the server's ticks: s->tick less the time the others are shown late */
        p->doing = a->now.doing; p->doing_arg = a->now.doing_arg; p->doing_since = s->tick - (u64)maxi((i32)(at - a->since), 0); p->doing_until = 0; p->seat_yaw = p->yaw;
        p->draw = (float)a->now.draw / 15; p->swing = a->now.flags & ACT_SWING ? 0.2f : 0;
        /* Nobody learns another's health. A blow shows as a dip that heals by itself, which is all the body animation asks for */
        if (a->hits != a->now.hits) { a->hits = a->now.hits; a->health = maxf(a->health - 12, 20); }
        a->health = minf(a->health + 2 * SIM_DT, 100);
        p->life.health = a->health;
        p->hotbar = 0;
        if ((stack_empty(&p->bag[0]) ? NONE16 : p->bag[0].item) != a->now.def) p->bag[0] = stack_of(s->c, a->now.def);
        if (!stack_empty(&p->bag[0])) p->bag[0].charge = !a->now.empty;      /* loaded or not is all that shows */
        for (int k = 0; k < WEAR_COUNT; k++) if ((stack_empty(&p->worn[k]) ? NONE16 : p->worn[k].item) != a->now.worn[k]) p->worn[k] = stack_of(s->c, a->now.worn[k]);
        top = (int)i + 1;
    }
    if (s) s->player_top = maxi(top, 1);
    top = 0;
    for (u32 i = 0; i < MAX_CREATURES; i++) {
        actor *const a = &cl->creatures[i];
        const int here = a->have == AG_ALL && a->count;
        if (here) place(cl, a, at, NK_CREATURE); else a->shown = 0;
        if (!s) continue;
        creature *const c = &s->creatures[i];
        if (!here) { if (c->used) { memset(c, 0, sizeof *c); c->target = c->base = NOBODY; c->body_id = PHYS_NONE; c->target_piece = NONE32; } continue; }
        if (a->anim_shown != a->now.anim) { a->anim_shown = a->now.anim; a->anim_time = 0; }
        a->anim_time += SIM_DT;
        c->used = 1; c->def = a->now.def; c->anim = a->now.anim; c->anim_time = a->anim_time;
        c->mode = a->now.flags & ACT_DEAD ? CM_DEAD : a->moving ? CM_WANDER : CM_IDLE;
        /* as much as a bar needs: told for what is near, after us or fought by us, and whole until then */
        c->hp = a->now.flags & ACT_DEAD ? 0 : s->c->creatures[c->def].hp * (a->told ? (float)maxi(a->now.vital, 1) / VITAL_FULL : 1);
        c->body.pos = a->pos; c->body.vel = a->vel; c->body.grounded = (a->now.flags & ACT_GROUNDED) != 0;
        c->yaw = c->target_yaw = a->yaw;
        c->target = c->base = NOBODY; c->body_id = PHYS_NONE; c->target_piece = NONE32;
        top = (int)i + 1;
    }
    if (s) s->creature_top = top;            /* filled by hand: the loops of scene and simulation stop there */
}

/* --- what the server says --- */

/* --- the things of the world, as the server tells them square by square --- */

static void piece_body(sim *s, u32 i) {
    piece *const p = &s->pieces[i];
    if (p->body != PHYS_NONE) phys_remove(s->phys, p->body);
    p->body = PHYS_NONE;
    if (!p->used) return;
    const piece_def *const d = &s->c->pieces[p->def];
    if (d->model >= s->c->model_count || !s->c->models[d->model].box_count) return;
    vec3 pos; float yaw;
    piece_pose(p, d, &pos, &yaw);
    p->body = phys_add(s->phys, BODY_PIECE, i, pos, yaw, 1, s->c->boxes + s->c->models[d->model].box_first, s->c->models[d->model].box_count);
}
/* What lies there to be looked at and opened: the same low boxes the server has (survival.c, creatures.c) */
static void box_body(sim *s, u32 i) {
    static const box left = { { 0, 0.2f, 0 }, { 0.45f, 0.2f, 0.3f } }, carcass = { { 0, 0.25f, 0 }, { 0.5f, 0.25f, 0.5f } };
    container *const k = &s->containers[i];
    if (i < (u32)s->layout->loot_count) return;                 /* the world's crates stand as the seed put them */
    if (k->body != PHYS_NONE) phys_remove(s->phys, k->body);
    k->body = PHYS_NONE;
    if (!k->used || k->kind != 2) return;
    const creature *const c = k->owner < MAX_CREATURES && s->creatures[k->owner].used ? &s->creatures[k->owner] : 0;
    if (k->owner == NONE32) k->body = phys_add(s->phys, BODY_LOOT, i, k->pos, 0, 1, &left, 1);
    else k->body = phys_add(s->phys, BODY_LOOT, i, k->pos, c ? c->yaw : 0, c ? clampf(s->c->creatures[c->def].radius * 1.6f, 0.6f, 1.8f) : 1, &carcass, 1);
}
static void node_body(sim *s, u32 i, int gone) {
    node_state *const n = &s->nodes[i];
    if ((int)n->gone == gone) return;
    if (n->body != PHYS_NONE) phys_remove(s->phys, n->body);
    n->gone = (u8)gone;
    node_add_body(s, i);
}
static void device_blank(device *d) {
    *d = (device){ .container = NONE16, .power_net = NONE16, .water_net = NONE16, .filter = NONE16, .target = NONE32 };
    for (int q = 0; q < QUEUE_LEN; q++) { d->queue[q].recipe = NONE16; d->queue[q].who = NOBODY; for (int k = 0; k < 6; k++) d->queue[q].inputs[k] = EMPTY_STACK; }
}

/* A device has two tellers: its square says how it looks from outside, PM_OWN what its panel shows while we have it
 * open. They travel on different streams. So the outside is kept, and stands again when the panel shuts. */
static void device_outside(client *cl, u32 i) {
    device *const d = &cl->s->devices[i];
    const u8 o = cl->dev_out[i];
    if (!d->used || cl->s->players[cl->me].open_device == i) return;
    d->satisfied = (float)(o & 15) / 8;
    d->fuel = o & 16 ? maxf(d->fuel, 1) : 0;
    d->queue[0].count = o & 32 ? (u16)maxi(d->queue[0].count, 1) : 0;
}

static void thing_apply(client *cl, int kind, const net_thing *m) {
    sim *const s = cl->s;
    const u32 i = m->index;
    cl->n.things++;
    if (!s) return;
    switch (kind) {
    case TK_PIECE: {
        piece *const p = &s->pieces[i];
        const u32 body = p->body;
        const int moved = !p->used || !m->used || p->def != m->piece.def || p->open != m->piece.open || memcmp(&p->pos, &m->piece.pos, sizeof p->pos) || p->yaw != m->piece.yaw;
        cl->n.pieces++;
        free(s->base_cells); s->base_cells = 0;         /* which base stands in which square follows from the pieces: asked for, it is made again */
        if (m->used) { *p = m->piece; p->body = body; }
        else *p = (piece){ .def = NONE16, .device = NONE16, .owner = NONE16, .base = NONE16, .body = body };
        if (moved) piece_body(s, i);                    /* a blow that only took health leaves the body alone */
        if (m->used) s->piece_top = maxi(s->piece_top, (int)i + 1);
        else while (s->piece_top > 0 && !s->pieces[s->piece_top - 1].used) s->piece_top--;
        break;
    }
    case TK_DEVICE: {
        device *const d = &s->devices[i];
        if (!m->used) { device_blank(d); while (s->device_top > 0 && !s->devices[s->device_top - 1].used) s->device_top--; break; }
        const device *const n = &m->device;
        if (!d->used || d->kind != n->kind || d->piece != n->piece) device_blank(d);
        d->used = 1; d->kind = n->kind; d->active = n->active; d->starved = n->starved; d->piece = n->piece; d->container = n->container; d->filter = n->filter;
        d->aim_yaw = n->aim_yaw; d->aim_pitch = n->aim_pitch; d->target = n->target;
        /* whose work is in it or was a moment ago: sim_may_open asks. Not while we look into it ourselves: the panel says more */
        d->user = n->user; d->held = (u32)s->tick + n->held;
        if (s->players[cl->me].open_device != i) d->queue[0].who = n->queue[0].who;
        cl->dev_out[i] = (u8)((u32)(clampf(n->satisfied, 0, 1) * 8) | (n->fuel > 0 ? 16u : 0) | (n->queue[0].count ? 32u : 0));
        device_outside(cl, i);
        s->device_top = maxi(s->device_top, (int)i + 1);
        break;
    }
    case TK_LINK:
        s->links[i] = m->used ? m->link : (link){ 0 };
        if (m->used) s->link_top = maxi(s->link_top, (int)i + 1);
        else while (s->link_top > 0 && !s->links[s->link_top - 1].used) s->link_top--;
        break;
    case TK_BOX: {
        container *const k = &s->containers[i];
        const int loot = i < (u32)s->layout->loot_count;
        if (!m->used) {
            if (loot) { k->looted = 0; break; }         /* as the seed made it */
            const u32 body = k->body;
            *k = (container){ .body = body };
            box_body(s, i);                             /* the top stays, as in the world itself: the picture of this one is taken away below it */
            break;
        }
        const int fresh = !k->used || k->kind != m->box.kind || k->owner != m->box.owner;
        if (fresh) for (int q = 0; q < CONTAINER_SLOTS; q++) k->slot[q] = EMPTY_STACK;      /* another's leftovers are not in this one */
        const int moved = fresh || memcmp(&k->pos, &m->box.pos, sizeof k->pos) != 0;
        if (!k->used) k->body = PHYS_NONE;
        k->used = 1; k->slots = m->box.slots; k->looted = m->box.looted; k->kind = m->box.kind; k->owner = m->box.owner; k->player = m->box.player; k->pos = m->box.pos;
        if (moved) box_body(s, i);
        s->container_top = maxi(s->container_top, (int)i + 1);
        break;
    }
    case TK_DROP:
        s->drops[i] = m->used ? (drop){ .used = 1, .stack = m->drop.stack, .pos = m->drop.pos } : (drop){ .stack = EMPTY_STACK };
        if (m->used) s->drop_top = maxi(s->drop_top, (int)i + 1);
        else while (s->drop_top > 0 && !s->drops[s->drop_top - 1].used) s->drop_top--;
        break;
    default: {
        if (i >= (u32)s->layout->node_count) break;
        const node_spawn *const at = &s->layout->nodes[i];
        node_body(s, i, m->used ? m->node.gone : 0);
        s->nodes[i].hp = m->used ? m->node.hp : maxf(s->c->nodes[at->type].hp * at->scale, 0.1f);
        break;
    }
    }
}

/* The server starts a square over: whatever we believe to be in it is not */
static void things_forget(client *cl, int kind, u32 cell) {
    sim *const s = cl->s;
    if (!s) return;
    const int top = kind == TK_PIECE ? s->piece_top : kind == TK_DEVICE ? s->device_top : kind == TK_LINK ? s->link_top : kind == TK_BOX ? s->container_top
                  : kind == TK_DROP ? s->drop_top : s->layout->node_count;
    for (int i = top - 1; i >= 0; i--) {
        vec3 pos;
        if (!proto_thing_at(s, kind, (u32)i, &pos) || thing_cell(pos) != cell) continue;
        const net_thing gone = { .index = (u32)i };
        thing_apply(cl, kind, &gone);
        cl->n.things--;
    }
}

static int things_in(client *cl, bitio *b) {
    proto_things head = { 0 };
    proto_things_x(b, &head);
    if (b->bad) return -1;
    /* everything is read once before anything of it is believed */
    const bitio start = *b;
    for (int pass = 0; pass < 2; pass++) {
        *b = start;
        if (pass && head.reset) things_forget(cl, (int)head.kind, head.cell);
        for (u32 i = 0; i < head.count; i++) {
            net_thing m = { 0 };
            proto_thing_x(b, (int)head.kind, &m, cl->cfg.c);
            if (b->bad) return -1;
            if (pass) thing_apply(cl, (int)head.kind, &m);
        }
    }
    return 0;
}

/* --- what flies: told with the snapshots, moved on in between, forgotten when no longer told --- */

static void shots_in(client *cl, bitio *b) {
    static _Thread_local proto_shots m;
    sim *const s = cl->s;
    proto_shots_x(b, &m, cl->cfg.c);
    if (b->bad) { cl->n.malformed++; return; }
    if (cl->any_shots && (i32)(m.tick - cl->shot_tick) <= 0) return;
    cl->shot_tick = m.tick; cl->any_shots = 1;
    cl->n.shots += m.count;
    if (!s) return;
    u8 listed[MAX_PROJECTILES / 8] = { 0 };
    for (u32 i = 0; i < m.count; i++) {
        const net_shot *const n = &m.shot[i];
        projectile *const p = &s->projectiles[n->index];
        *p = (projectile){ .used = 1, .from_player = n->from_player, .kind = n->kind, .pos = n->pos, .vel = n->vel, .life = 1, .gravity = n->gravity, .item = NONE16, .owner = n->owner,
                           .thrown = n->item == NONE16 ? EMPTY_STACK : stack_of(s->c, n->item) };
        cl->shot_seen[n->index] = cl->tick;
        listed[n->index / 8] |= (u8)(1 << n->index % 8);
        s->projectile_top = maxi(s->projectile_top, (int)n->index + 1);
    }
    /* The list is all that moves near us (and with `all`, all that lies still): what is not on it is over */
    if (m.count < PROTO_SHOTS) for (int i = 0; i < s->projectile_top; i++) {
        projectile *const p = &s->projectiles[i];
        if (!p->used || (listed[i / 8] >> i % 8 & 1)) continue;
        const int still = p->vel.x == 0 && p->vel.y == 0 && p->vel.z == 0;
        if (!still || m.all) *p = (projectile){ .thrown = EMPTY_STACK };
    }
}
static void shots_move(client *cl) {
    sim *const s = cl->s;
    int top = 0;
    for (int i = 0; i < s->projectile_top; i++) {
        projectile *const p = &s->projectiles[i];
        if (!p->used) continue;
        const int still = p->vel.x == 0 && p->vel.y == 0 && p->vel.z == 0;
        /* two lists lost in a row, or the server has nothing more to say about it */
        if (cl->tick - cl->shot_seen[i] > (still ? 90u : 9u)) { *p = (projectile){ .thrown = EMPTY_STACK }; continue; }
        if (!still) { p->vel.y -= p->gravity * SIM_DT; p->pos = v3_mad(p->pos, p->vel, SIM_DT); }
        top = i + 1;
    }
    s->projectile_top = top;
}

/* --- what is ours alone --- */

/* When our crew's founder was last here: told with what is ours, kept where the rules look for it. The crew itself
 * comes in another message, so this is done after either */
static void founder_seen(client *cl) {
    sim *const s = cl->s;
    const u32 me = cl->self.person;
    if (!s || me >= MAX_PEOPLE || !s->people[me].used || !s->people[me].crew) return;
    const crew *const mine = &s->crews[s->people[me].crew - 1];
    if (mine->used && mine->founder < MAX_PEOPLE && mine->founder != me && s->people[mine->founder].used) s->people[mine->founder].seen = cl->self.founder_seen;
}

/* Who is who: people, crews, bases. What is ours alone of our own record came with PM_OWN and stays */
static int folk_in(client *cl, bitio *b) {
    sim *const s = cl->s;
    proto_folk head = { 0 };
    proto_folk_x(b, &head);
    for (u32 k = 0; k < head.count && !b->bad; k++) {
        if (head.kind == FK_PERSON) {
            net_person m = { 0 };
            proto_person_x(b, &m);
            if (b->bad || !s) continue;
            person *const q = &s->people[m.index];
            /* the slot it had is nobody's now, unless the same message says whose */
            if (q->used && q->slot < MAX_PLAYERS && s->players[q->slot].person == m.index && !(m.used && m.here && m.slot == q->slot)) s->players[q->slot].person = NOBODY;
            if (!m.used) { memset(q, 0, sizeof *q); while (s->people_top > 0 && !s->people[s->people_top - 1].used) s->people_top--; continue; }
            q->used = 1; q->slot = m.here ? m.slot : NOBODY; q->crew = m.crew;
            memcpy(q->name, m.name, NAME_SIZE);
            if (m.here) s->players[m.slot].person = (u16)m.index;
            s->people_top = maxi(s->people_top, (int)m.index + 1);
        } else if (head.kind == FK_CREW) {
            net_crew m = { 0 };
            proto_crew_x(b, &m);
            if (!b->bad && s) s->crews[m.index] = m.c;
        } else {
            net_base m = { 0 };
            proto_base_x(b, &m);
            if (b->bad || !s) continue;
            base_state *const at = &s->bases[m.index];
            /* only what the rules ask of a base: that it is there, whose it is, whether it is more than a hut */
            if (!m.used) { *at = (base_state){ 0 }; while (s->base_top > 0 && !s->bases[s->base_top - 1].used) s->base_top--; continue; }
            if (!at->used) *at = (base_state){ .who = NOBODY };
            at->used = 1; at->holder = m.holder; at->pieces = m.pieces;
            s->base_top = maxi(s->base_top, (int)m.index + 1);
        }
    }
    cl->n.folk += head.count;
    founder_seen(cl);
    return b->bad || bits_left(b) >= 1 ? -1 : 0;
}

static int own_in(client *cl, bitio *b) {
    static _Thread_local struct { own_bag bag; own_craft craft; own_know know; float skill[SKILL_COUNT]; own_misc misc; own_box box; own_panel panel; own_person self; own_show show; own_left left; own_raid raid; own_pipes pipes; own_stock stock; } m;
    const content *const c = cl->cfg.c;
    sim *const s = cl->s;
    u32 parts = 0;
    bits_uint(b, &parts, 1, OWN_ALL);
    memset(&m, 0, sizeof m);
    if (parts & OWN_BAG) proto_own_bag_x(b, &m.bag, c);
    if (parts & OWN_CRAFT) proto_own_craft_x(b, &m.craft, c);
    if (parts & OWN_KNOW) proto_own_know_x(b, &m.know, c);
    if (parts & OWN_SKILL) proto_own_skill_x(b, m.skill);
    if (parts & OWN_MISC) proto_own_misc_x(b, &m.misc);
    if (parts & OWN_BOX) proto_own_box_x(b, &m.box, c);
    if (parts & OWN_PANEL) proto_own_panel_x(b, &m.panel, c);
    if (parts & OWN_PERSON) proto_own_person_x(b, &m.self);
    if (parts & OWN_SHOW) proto_own_show_x(b, &m.show);
    if (parts & OWN_LEFT) proto_own_left_x(b, &m.left);
    if (parts & OWN_RAID) proto_own_raid_x(b, &m.raid);
    if (parts & OWN_PIPES) proto_own_pipes_x(b, &m.pipes);
    if (parts & OWN_STOCK) proto_own_stock_x(b, &m.stock, c);
    /* of what one died: a kind of creature there is, or a person, or nobody */
    if ((parts & OWN_SHOW) && m.show.harm == HARM_CREATURE && m.show.harm_what > (u32)c->creature_count) b->bad = 1;
    if (b->bad || bits_left(b) >= 1) return -1;
    cl->n.own++;
    cl->own_parts |= (u16)parts;
    if (parts & OWN_LEFT) cl->left = m.left;
    if (parts & OWN_PIPES) cl->pipes = m.pipes;
    if (parts & OWN_RAID) {
        for (u32 i = 0; s && i < cl->raid.count; i++) { base_state *const at = &s->bases[cl->raid.at[i].base]; at->raid = RAID_NONE; at->timer = 0; }     /* over, or no business of ours any more */
        cl->raid = m.raid;
    }
    if (!s) return 0;
    if (parts & OWN_STOCK) proto_stock_apply(s->stock_told, &m.stock);
    player *const p = &s->players[cl->me];
    if (parts & OWN_BAG) for (int i = 0; i < OWN_SLOTS; i++) if (m.bag.mask >> i & 1) *(i < BAG_SLOTS ? &p->bag[i] : &p->worn[i - BAG_SLOTS]) = m.bag.slot[i];
    if (parts & OWN_CRAFT) for (int i = 0; i < QUEUE_LEN; i++) {
        p->craft[i].recipe = m.craft.q[i].recipe; p->craft[i].count = m.craft.q[i].count; p->craft[i].progress = m.craft.q[i].progress;
        memcpy(p->craft[i].inputs, m.craft.q[i].inputs, sizeof p->craft[i].inputs);
    }
    if (parts & OWN_KNOW) { memcpy(p->known, m.know.known, sizeof p->known); memcpy(p->studied, m.know.studied, sizeof p->studied); p->insight = m.know.insight; }
    if (parts & OWN_SKILL) memcpy(p->skill, m.skill, sizeof p->skill);
    if (parts & OWN_MISC) {
        const u32 was = p->open_device;
        p->bed_piece = m.misc.bed_piece; p->open_container = m.misc.open_container; p->open_device = m.misc.open_device; p->stats = m.misc.stats; p->caves_seen = m.misc.caves_seen;
        if (was != p->open_device && was < MAX_DEVICES) device_outside(cl, was);
        /* god stays on here whatever the server allows: what hurts is the server's to say */
        p->cheats.noclip = m.misc.cheats.noclip; p->cheats.build_free = m.misc.cheats.build_free; p->cheats.craft_free = m.misc.cheats.craft_free;
        cl->god = m.misc.cheats.god;
    }
    if (parts & OWN_BOX) {
        container *const k = &s->containers[m.box.index];
        /* It may not have been told as a thing yet; what is in it is ours to see all the same */
        for (u32 i = 0; i < m.box.slots; i++) if (m.box.mask >> i & 1) k->slot[i] = m.box.slot[i];
        if (k->used) k->slots = (u8)m.box.slots;
    }
    if (parts & OWN_PANEL) {
        device *const d = &s->devices[m.panel.index];
        d->stored = m.panel.stored; d->water_stored = m.panel.water_stored; d->temperature = m.panel.temperature; d->fuel = m.panel.fuel;
        d->satisfied = m.panel.satisfied; d->progress = m.panel.progress; d->timer = m.panel.timer;
        for (int i = 0; i < QUEUE_LEN; i++) {
            d->queue[i].recipe = m.panel.q[i].count ? m.panel.q[i].recipe : NONE16; d->queue[i].count = m.panel.q[i].count; d->queue[i].who = m.panel.q[i].who;
            memcpy(d->queue[i].inputs, m.panel.q[i].inputs, sizeof d->queue[i].inputs);
        }
    }
    if (parts & OWN_SHOW) {
        p->look = m.show.look; p->hits = m.show.hits; p->hit_from = m.show.hit_from; p->harm = m.show.harm; p->harm_what = m.show.harm_what;
        p->doing = m.show.doing; p->doing_arg = m.show.doing_arg; p->doing_since = m.show.since; p->doing_until = m.show.until; p->seat = 0;
        if (player_rests(p)) { p->seat_yaw = m.show.yaw; p->stood = m.show.stood; }
    }
    if (parts & OWN_PERSON) {
        p->person = m.self.person; p->unstuck_at = m.self.unstuck_at; p->fight_until = m.self.fight_until;
        if (m.self.person < MAX_PEOPLE) {
            /* name, crew and slot come with everybody's (PM_FOLK); this is what is ours alone */
            person *const q = &s->people[m.self.person];
            q->used = 1; q->slot = (u16)cl->me; q->crew = m.self.crew; q->invite = m.self.invite; q->grace_crew = m.self.grace_crew; q->grace_person = m.self.grace_person;
            q->rights = m.self.rights; q->pieces = m.self.pieces; q->devices = m.self.devices;
            q->joined = m.self.joined; q->invited = m.self.invited; q->grace_until = m.self.grace_until; q->unstuck = m.self.unstuck;
            s->people_top = maxi(s->people_top, (int)m.self.person + 1);
            cl->self = m.self;
            founder_seen(cl);
        }
    }
    return 0;
}

static void clock_in(client *cl, u32 tick) {
    const i32 d = (i32)(tick - cl->tick);
    if (!cl->clocked) { cl->offset = cl->offset_old = cl->offset_new = d; cl->late = cl->late_old = cl->late_new = 0; cl->clocked = 1; cl->clock_turn = cl->tick; }
    if (cl->tick - cl->clock_turn > CLOCK_WINDOW) { cl->offset_old = cl->offset_new; cl->offset_new = d; cl->late_old = cl->late_new; cl->late_new = 0; cl->clock_turn = cl->tick; }
    cl->offset_new = maxi(cl->offset_new, d);
    const i32 offset = maxi(cl->offset_old, cl->offset_new);
    cl->late_new = maxi(cl->late_new, mini(offset - d, DELAY_MAX));
    /* The clock only moves in whole steps when it is clearly off, so that the others don't jitter with every packet */
    if (offset > cl->offset || cl->offset - offset > 1) cl->offset = offset;
    cl->late = maxi(cl->late_old, cl->late_new) - 1;     /* one tick of lateness is in the 100 ms already */
}

static void snapshot(client *cl, bitio *b) {
    sim *const s = cl->s;
    u32 tick = 0, ack = 0, flag = 0;
    proto_self self = { 0 };
    proto_body body = { 0 };
    proto_world world = { 0 };
    bits_uint(b, &tick, 0, ~0u); bits_uint(b, &ack, 0, ~0u);
    proto_self_x(b, &self);
    bits_flag(b, &flag);
    const u32 has_body = flag;
    if (has_body) proto_body_x(b, &body, cl->cfg.c);
    bits_flag(b, &flag);
    const u32 has_world = flag;
    if (has_world) proto_world_x(b, &world);
    if (b->bad) { cl->n.malformed++; return; }
    cl->n.snapshots++;
    const int newer = !cl->any_snap || (i32)(tick - cl->snap_tick) > 0;
    if (newer) {
        cl->snap_tick = tick; cl->any_snap = 1;
        clock_in(cl, tick);
        if (s) predict_correct(&cl->pr, s, cl->me, &self, ack); else cl->pr.acked = ack;
    } else cl->n.stale++;
    if (has_body && (!cl->any_body || (i32)(tick - cl->body_tick) > 0)) {
        cl->body_tick = tick; cl->any_body = 1;
        if (s) {
            player *const p = &s->players[cl->me];
            const survival keep = p->life;
            p->life = body.life;
            p->life.stamina = keep.stamina; p->life.dead = keep.dead; p->life.sleeping = keep.sleeping;
            p->carry_weight = body.carry_weight; p->carry_max = body.carry_max; p->spawn = body.spawn;
        }
    }
    if (has_world && (!cl->any_world || (i32)(tick - cl->world_tick) > 0)) {
        cl->world_tick = tick; cl->any_world = 1;
        if (s) {
            weather *const w = &s->weather;
            const weather *const n = &world.weather;
            w->kind = n->kind; w->season = n->season; w->intensity = n->intensity; w->wind = n->wind; w->wind_yaw = n->wind_yaw;
            w->cloud = n->cloud; w->rain = n->rain; w->snow = n->snow; w->dust = n->dust; w->acid = n->acid; w->flood = n->flood;
            s->climate_stage = world.climate_stage;
            const double now = world.time + (double)(i32)(cl->tick + (u32)cl->offset - tick) * (double)SIM_DT, off = now - s->time;
            s->time = fabs(off) > 0.5 ? now : s->time + off * 0.1;
        }
    }
    for (int guard = 0; guard < MAX_PLAYERS + MAX_CREATURES + 8; guard++) {
        u32 kind = 0, index = 0, groups = 0;
        bits_flag(b, &flag);
        if (b->bad || !flag) break;
        bits_uint(b, &kind, 0, 1);
        bits_uint(b, &index, 0, kind == NK_PLAYER ? MAX_PLAYERS - 1 : MAX_CREATURES - 1);
        bits_uint(b, &groups, 1, 16);
        if (b->bad) break;
        actor *const a = kind == NK_PLAYER ? &cl->players[index] : &cl->creatures[index];
        if (groups == 16) {
            u32 newest = a->floor;
            for (int g = 0; g < AG_COUNT; g++) if ((a->have >> g & 1) && (i32)(a->stamp[g] - newest) > 0) newest = a->stamp[g];
            if (!a->have || (i32)(tick - newest) >= 0) { memset(a, 0, sizeof *a); a->floor = tick; }
            continue;
        }
        net_actor in = { 0 };
        proto_actor_x(b, &in, (int)kind, groups, cl->cfg.c);
        if (b->bad) break;
        if (a->floor && (i32)(tick - a->floor) <= 0) continue;
        if (in.told) groups |= AG_VITAL;        /* it came with what the creature does */
        for (int g = 0; g < AG_COUNT; g++) {
            const int had = 1 << g == AG_VITAL ? a->told : a->have >> g & 1;
            if (!(groups >> g & 1) || (had && (i32)(tick - a->stamp[g]) < 0)) continue;
            a->stamp[g] = tick;
            if (1 << g == AG_VITAL) { a->now.vital = in.vital; a->told = 1; continue; }
            a->have |= (u8)(1 << g);
            switch (1 << g) {
            case AG_MOVE: a->now.pos = in.pos; a->now.vel = in.vel; push(a, tick); cl->n.player_moves += kind == NK_PLAYER; break;
            case AG_LOOK: a->now.yaw = in.yaw; a->now.pitch = in.pitch; break;
            case AG_GEAR: a->now.def = in.def; a->now.look = in.look; memcpy(a->now.worn, in.worn, sizeof in.worn); break;
            default:
                a->now.flags = in.flags; a->now.anim = in.anim; a->now.draw = in.draw; a->now.empty = in.empty;
                a->now.doing = in.doing; a->now.doing_arg = in.doing_arg; a->now.doing_since = in.doing_since; a->now.hits = in.hits; a->now.hit_from = in.hit_from;
                a->since = tick - (u16)((u16)tick - in.doing_since);
                break;
            }
        }
    }
    if (b->bad) cl->n.malformed++;
}

static void message(client *cl, const host_event *e) {
    bitio b = bits_reader(e->data, e->len);
    u32 type = 0, count = 0;
    bits_uint(&b, &type, 0, 255);
    if (e->stream == CHAN_UNRELIABLE) {
        if (type == PM_SNAPSHOT && cl->state == CL_PLAYING) { cl->n.snapshot_bytes += e->len; snapshot(cl, &b); }
        else if (type == PM_SHOTS && cl->state == CL_PLAYING) shots_in(cl, &b);
        else if (type == PM_MATES && cl->state == CL_PLAYING) { proto_mates m = { 0 }; proto_mates_x(&b, &m); if (!b.bad) { cl->mates = m; cl->mates_tick = cl->tick; } }
        return;
    }
    switch (type) {
    case PM_WELCOME: {
        proto_welcome m = { 0 };
        proto_welcome_x(&b, &m);
        if (b.bad || cl->state != CL_CONNECTING) break;
        cl->seed = m.seed; cl->map = (world_map)m.map; cl->gen = m.gen; cl->rules = m.rules;
        cl->state = CL_MAKING;
        if (cl->attached) ready(cl);
        return;
    }
    case PM_ENTER: {
        proto_enter m = { 0 };
        proto_enter_x(&b, &m);
        if (b.bad || cl->state != CL_ENTERING) break;
        cl->me = m.slot; cl->entered = m.tick;
        if (cl->s) {
            /* The world was made with a character in place 0. Ours may have another number. */
            sim *const s = cl->s;
            player mine = s->players[0];
            s->players[0].used = s->players[0].online = 0;
            mine.used = mine.online = 1;
            mine.cheats.god = 1;            /* what hurts is the server's to say: nothing the prediction does may take health */
            s->players[m.slot] = mine;
            s->player_top = (int)m.slot + 1;
            s->time = m.time; s->tick = m.tick;
        }
        cl->state = CL_PLAYING;
        return;
    }
    case PM_ROSTER: {
        proto_roster m = { 0 };
        proto_roster_x(&b, &m);
        if (b.bad) break;
        if (m.here) cl->who[m.slot] = m; else cl->who[m.slot] = (proto_roster){ .slot = m.slot };
        return;
    }
    case PM_INFO: {
        proto_info m = { 0 };
        proto_info_x(&b, &m);
        if (b.bad) break;
        cl->info = m;
        return;
    }
    case PM_PINGS: {
        proto_pings m = { 0 };
        proto_pings_x(&b, &m);
        if (b.bad) break;
        for (u32 i = 0; i < m.count; i++) cl->who[m.slot[i]].ping_ms = m.ms[i];
        return;
    }
    case PM_CHAT: {
        proto_chat m = { 0 };
        proto_chat_x(&b, &m);
        if (b.bad) break;
        if (cl->said_in - cl->said_out == CHAT_KEPT) cl->said_out++;        /* nobody reads: the oldest goes */
        cl->said[cl->said_in++ % CHAT_KEPT] = m;
        return;
    }
    case PM_EVENTS:
        bits_uint(&b, &count, 0, 255);
        if (!count || count > PROTO_EVENTS) break;
        for (u32 i = 0; i < count && !b.bad; i++) {
            sim_event ev = { 0 };
            proto_event_x(&b, &ev);
            if (b.bad) break;
            ev.to = (u16)cl->me;
            cl->n.events++;
            if (cl->inbox_count < INBOX) cl->inbox[cl->inbox_count++] = ev;
        }
        if (!b.bad) return;
        break;
    case PM_THINGS:
        if (!things_in(cl, &b)) return;
        break;
    case PM_OWN:
        if (!own_in(cl, &b)) return;
        break;
    case PM_FOLK:
        if (!folk_in(cl, &b)) return;
        break;
    case PM_HUSH: {
        proto_hush m = { 0 };
        proto_hush_x(&b, &m);
        if (b.bad) break;
        cl->hush = m.tenths ? m.tenths : 1;
        return;
    }
    case PM_BANS: {
        static _Thread_local proto_bans m;
        proto_bans_x(&b, &m);
        if (b.bad) break;
        if (m.first) cl->ban_count = 0;
        for (u32 i = 0; i < m.count && cl->ban_count < CLIENT_BANS; i++) { cl->ban[cl->ban_count].id = m.ban[i].id; memcpy(cl->ban[cl->ban_count++].name, m.ban[i].name, PROTO_NAME); }
        return;
    }
    case PM_CASE: {
        static _Thread_local proto_case m;
        proto_case_x(&b, &m);
        if (b.bad) break;
        /* the last few unread are kept */
        if (!cl->cases && !(cl->cases = calloc(CASES, PROTO_CASE))) return;
        if (cl->case_in - cl->case_out == CASES) cl->case_out++;
        memcpy(cl->cases[cl->case_in++ % CASES], m.json, PROTO_CASE);
        return;
    }
    case PM_SETTLED:
        cl->settled = 1;
        return;
    default: break;
    }
    cl->n.malformed++;
}

client_state client_update(client *cl) {
    host_event e;
    host_update(cl->h);
    while (host_next(cl->h, &e)) {
        if (e.conn != cl->conn) continue;
        if (e.type == HOST_CONNECTED) {
            u8 buf[64];
            bitio b = bits_writer(buf, sizeof buf);
            u32 type = PM_HELLO;
            proto_hello m = { .version = PROTO_VERSION, .content = proto_content_hash(cl->cfg.c) };
            snprintf(m.name, sizeof m.name, "%s", cl->name);
            bits_uint(&b, &type, 0, 255);
            proto_hello_x(&b, &m);
            say(cl, PS_CONTROL, &b);
        } else if (e.type == HOST_MESSAGE && cl->state != CL_ENDED) message(cl, &e);
        else if (e.type == HOST_DISCONNECTED) end(cl, e.reason, e.text);
    }
    return cl->state;
}

void client_tick(client *cl, const sim_input *held, const sim_cmd *cmds, int count) {
    if (cl->state != CL_PLAYING) return;
    sim *const s = cl->s;
    sim_input in = *held;
    sim_input_clean(&in);
    proto_input_snap(&in);                  /* the numbers the server will get, so that both move the same body */
    cl->tick++; cl->n.ticks++;
    if (s) { s->event_count = 0; predict_step(&cl->pr, s, cl->me, &in); }
    else cl->pr.in[++cl->pr.seq % PREDICT_INPUTS] = in;
    for (int i = 0; i < count; i++) {
        u8 buf[96];
        bitio b = bits_writer(buf, sizeof buf);
        u32 type = PM_COMMAND;
        sim_cmd m = cmds[i];
        bits_uint(&b, &type, 0, 255);
        proto_cmd_x(&b, &m);
        say(cl, PS_STATE, &b);
    }
    if (cl->tick % PROTO_INPUT_TICKS == 0) {
        u8 buf[128];
        bitio b = bits_writer(buf, sizeof buf);
        u32 type = PM_INPUT;
        proto_input m = { .seq = cl->pr.seq, .count = (u32)mini(PROTO_REPEAT, (int)mini((int)cl->pr.seq, PROTO_REPEAT)), .view = render_tick(cl) };
        for (u32 i = 0; i < m.count; i++) m.in[i] = cl->pr.in[(cl->pr.seq - i) % PREDICT_INPUTS];
        bits_uint(&b, &type, 0, 255);
        proto_input_x(&b, &m);
        if (!b.bad) host_send_unreliable(cl->h, cl->conn, buf, (u32)bits_size(&b), 0);
    }
    show(cl);
    if (s) {
        shots_move(cl);
        for (int i = 0; i < cl->inbox_count && s->event_count < MAX_EVENTS; i++) s->events[s->event_count++] = cl->inbox[i];
        s->time += (double)SIM_DT;
        /* the server's count, as far as we have heard of it: the times in people and crews are told in it */
        if (cl->clocked) {
            /* snapshots count in 32 bits; the rest is from when we came in, one more once the low half has gone round */
            const u32 low = cl->tick + (u32)cl->offset;
            s->tick = ((cl->entered >> 32) + (low < (u32)cl->entered && (u32)cl->entered - low > 1u << 31)) << 32 | low;
        } else s->tick++;
        /* the raids we were told of, counted down here: the copy's bases answer raid_at as the server's do */
        for (u32 i = 0; i < cl->raid.count; i++) {
            base_state *const at = &s->bases[cl->raid.at[i].base];
            if (!at->used) continue;                    /* who is who has not said so yet */
            at->raid = cl->raid.at[i].raid; at->pos = cl->raid.at[i].pos;
            at->timer = cl->raid.at[i].until > s->tick ? (float)(cl->raid.at[i].until - s->tick) / SIM_HZ : 0;
        }
    }
    cl->inbox_count = 0;
    host_flush(cl->h);
}

client *client_create(const client_config *cfg) {
    client *const cl = calloc(1, sizeof *cl);
    if (!cl) die("out of memory");
    cl->cfg = *cfg;
    cl->self.person = NONE16;
    cl->pipes.dev = NONE32;
    snprintf(cl->name, sizeof cl->name, "%s", cfg->name ? cfg->name : "");      /* the caller's texts are not ours to keep */
    cl->cfg.name = cl->cfg.address = cl->cfg.password = 0;
    cl->cfg.host.listen = 0;
    proto_app_hash(cfg->c, cl->cfg.host.app_hash);
    cl->h = host_create(&cl->cfg.host);
    if (!cl->h) { free(cl); return 0; }
    cl->conn = host_connect(cl->h, cfg->address, cfg->port, cfg->password, cfg->pinned);
    if (!cl->conn) end(cl, NET_LOOKUP, "");
    return cl;
}

void client_destroy(client *cl) {
    if (!cl) return;
    host_destroy(cl->h);
    free(cl->cases);
    free(cl);
}
