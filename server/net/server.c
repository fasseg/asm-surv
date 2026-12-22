#include "net/server.h"
#include <stdio.h>
#include <stdlib.h>

/* What one client may be sent in a second, with everything: 25 kB with IP and UDP in front (docs/net_protocol.md) */
enum { DOWN_BYTES = 22000, PACKET_COST = 70 /* sealing, channel header, IPv4, UDP */, SMALL_SOUNDS = 2 /* of others, per tick */ };
enum { JOIN_TICKS = SERVER_JOIN_SECONDS * SIM_HZ, JOIN_ERRORS = 3 };
enum { SV_SESSIONS = MAX_PLAYERS + 32, SV_QUEUE = 32, SV_HISTORY = 16, SV_CMDS = 1024, SILENT_TICKS = 15, RAY_TARGETS = 12,
       S_FREE = 0, S_NEW, S_WELCOMED, S_PLAYING };
static_assert(SV_HISTORY * 1000 / SIM_HZ >= GUARD_REWIND_MS, "the past kept must cover the furthest look back");
static_assert((int)MAX_PLAYERS <= (int)GUARD_SLOTS && (int)MAX_PLAYERS <= (int)NK_INDEX && (int)MAX_CREATURES <= (int)NK_INDEX + 1, "numbering");

/* rev: the revision told. x, z: where that piece stood, in eighths of a metre; NO_PIECE in x when it was told that there is none */
typedef struct piece_known { u32 rev; i16 x, z; } piece_known;
#define NO_PIECE INT16_MIN

typedef struct session {
    u8 state, decoy_on, aim, any_input;
    u32 slot;
    host_conn conn;
    char name[PROTO_NAME];
    u8 key[SEC_KEY];
    /* inputs that arrived and wait for their tick */
    sim_input q[SV_QUEUE], last_in;
    u32 q_seq[SV_QUEUE], q_head, q_count;
    u32 last_seq, done_seq, view;
    int silent, backlog_hits;
    snap_client snap;
    interest see;
    piece_known *piece_seen;        /* what this client was last told of each piece */
    snap_wire decoy; u32 decoy_index; vec3 decoy_prev;
    u64 malformed;
    float rtt_ms, jitter_ms;
    u32 other_bytes;                /* events and pieces sent since the last snapshot: it is that much smaller */
    u32 ctop;                       /* the server's, and past its decoy */
    u8 role; u16 ping_told;
    u64 since; u32 errors;          /* before it plays: when it connected, and what it sent that made no sense */
} session;

struct server {
    server_config cfg;
    host *h; sim *s; guard *g;
    u64 content_hash, terrain_hash, layout_hash;
    session *sess;
    u16 by_host[4096];
    i16 of_player[MAX_PLAYERS];
    char note[PROTO_NOTE];
    snap_cache cache;
    vec3 (*past_player)[MAX_PLAYERS], (*past_creature)[MAX_CREATURES], kept_player[MAX_PLAYERS], kept_creature[MAX_CREATURES];
    u32 piece_rev[MAX_PIECES], piece_hash[MAX_PIECES];
    int piece_top;
    u8 hurt[MAX_PLAYERS], moved[MAX_CREATURES];
    u32 ctop;                       /* the most creature slots the world ever used: nobody looks further */
    sim_cmd cmds[SV_CMDS]; int cmd_count;
    server_stats n;
};

sim *server_sim(server *sv) { return sv->s; }
host *server_host(server *sv) { return sv->h; }
guard *server_guard(server *sv) { return sv->g; }
static session *of(const server *sv, u32 who) { return who < MAX_PLAYERS && sv->of_player[who] >= 0 ? &sv->sess[sv->of_player[who]] : 0; }
host_conn server_conn(const server *sv, u32 who) { const session *x = of(sv, who); return x ? x->conn : 0; }
const interest *server_interest(const server *sv, u32 who) { const session *x = of(sv, who); return x ? &x->see : 0; }
const char *server_name(const server *sv, u32 who) { const session *x = of(sv, who); return x ? x->name : ""; }
void server_get_stats(const server *sv, server_stats *out) { *out = sv->n; out->players = 0; for (int i = 0; i < MAX_PLAYERS; i++) out->players += sv->of_player[i] >= 0; }
void server_command(server *sv, const sim_cmd *cmd) { if (sv->cmd_count < SV_CMDS) sv->cmds[sv->cmd_count++] = *cmd; }

static session *by_conn(server *sv, host_conn c) {
    const u32 at = sv->by_host[c & 4095];
    return at && sv->sess[at - 1].state && sv->sess[at - 1].conn == c ? &sv->sess[at - 1] : 0;
}
/* Everything that leaves goes through here */
static int out(server *sv, session *x, int stream, const void *data, u32 len, u32 tag) {
    if (stream != CHAN_UNRELIABLE) x->other_bytes += len + 8;
    if (sv->cfg.spy) sv->cfg.spy(sv->cfg.spy_user, x->state == S_PLAYING ? x->slot : NOBODY, stream, data, len);
    return stream == CHAN_UNRELIABLE ? host_send_unreliable(sv->h, x->conn, data, len, tag) : host_send(sv->h, x->conn, stream, data, len);
}
static void say(server *sv, session *x, int stream, const bitio *b) { if (!b->bad) out(sv, x, stream, b->data, (u32)bits_size(b), 0); }

/* N6 brings crews into the simulation; until then nobody has one */
static u16 crew_of(const server *sv, u32 slot) { (void)sv; (void)slot; return 0; }

static void roster(server *sv, session *to, const session *about, int here) {
    u8 buf[64];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_ROSTER;
    proto_roster m = { .slot = about->slot, .here = (u8)here, .role = about->role, .crew = crew_of(sv, about->slot), .ping_ms = (u16)clampf(about->rtt_ms, 0, 4095) };
    snprintf(m.name, sizeof m.name, "%s", about->name);
    bits_uint(&b, &type, 0, 255);
    proto_roster_x(&b, &m);
    say(sv, to, PS_CONTROL, &b);
}

/* A line of talk to one session */
static void line_to(server *sv, session *to, u32 from, int kind, const char *text) {
    u8 buf[PROTO_CHAT + 16];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_CHAT;
    proto_chat m = { .from = from, .kind = (u8)kind };
    snprintf(m.text, sizeof m.text, "%s", text);
    bits_uint(&b, &type, 0, 255);
    proto_chat_x(&b, &m);
    say(sv, to, PS_CONTROL, &b);
}
void server_notice(server *sv, u32 who, const char *text) {
    for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING && (who >= MAX_PLAYERS || sv->sess[i].slot == who)) line_to(sv, &sv->sess[i], MAX_PLAYERS, CHAT_SERVER, text);
}
static void info_to(server *sv, session *to) {
    u8 buf[PROTO_TITLE + PROTO_NOTE + 32];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_INFO;
    proto_info m = { .slots = (u16)mini(sv->cfg.host.max_conns, MAX_PLAYERS), .rules = sv->s->rules, .locked = sv->cfg.host.password && sv->cfg.host.password[0], .role = to->role };
    for (int i = 0; i < MAX_PLAYERS; i++) m.players += sv->of_player[i] >= 0;
    snprintf(m.name, sizeof m.name, "%s", sv->cfg.host.name ? sv->cfg.host.name : "");
    snprintf(m.note, sizeof m.note, "%s", sv->note);
    bits_uint(&b, &type, 0, 255);
    proto_info_x(&b, &m);
    say(sv, to, PS_CONTROL, &b);
}
/* Round trips for the list: only those that moved by more than a few milliseconds */
static void pings(server *sv) {
    proto_pings m = { 0 };
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        const u16 ms = (u16)clampf(x->rtt_ms, 0, 4095);
        if (x->state != S_PLAYING || abs((int)ms - (int)x->ping_told) < 5) continue;
        m.slot[m.count] = (u8)x->slot; m.ms[m.count++] = x->ping_told = ms;
    }
    if (!m.count) return;
    u8 buf[MAX_PLAYERS * 3 + 16];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_PINGS;
    bits_uint(&b, &type, 0, 255);
    proto_pings_x(&b, &m);
    for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING) say(sv, &sv->sess[i], PS_CONTROL, &b);
}

/* --- coming and going --- */

static void leave(server *sv, session *x) {
    if (x->state == S_PLAYING) {
        /* N6 decides how long a body stays after its owner pulled the plug; until then it goes at once */
        sim_player_leave(sv->s, x->slot);
        guard_leave(sv->g, x->slot);
        sv->of_player[x->slot] = -1;
        sv->s->hold[x->slot] = 0;
        for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING && &sv->sess[i] != x) roster(sv, &sv->sess[i], x, 0);
        if (!sv->cfg.quiet) log_msg("server: %s left", x->name);
    }
    sv->by_host[x->conn & 4095] = 0;
    free(x->piece_seen);
    memset(x, 0, sizeof *x);
}

static void enter(server *sv, session *x) {
    sim *const s = sv->s;
    static const u8 nobody[SEC_KEY];
    int slot = -1;
    for (int i = 0; i < MAX_PLAYERS && slot < 0; i++) if (s->players[i].used && !memcmp(s->players[i].id, x->key, SEC_KEY)) slot = i;
    /* The character a new world starts with belongs to the first who comes, unless the owner said whose it is */
    if (slot < 0 && s->players[0].used && !s->players[0].online && !memcmp(s->players[0].id, nobody, SEC_KEY)) slot = 0;
    if (slot >= 0 && (s->players[slot].online || !sim_player_return(s, (u32)slot))) { host_kick(sv->h, x->conn, NET_BUSY, "this character is still in the world"); return; }
    if (slot < 0) slot = sim_player_add(s);
    if (slot < 0) { host_kick(sv->h, x->conn, NET_FULL, ""); return; }
    memcpy(s->players[slot].id, x->key, SEC_KEY);
    x->slot = (u32)slot;
    x->state = S_PLAYING;
    x->piece_seen = calloc(MAX_PIECES, sizeof *x->piece_seen);
    if (!x->piece_seen) die("out of memory");
    sv->of_player[slot] = (i16)(x - sv->sess);
    s->hold[slot] = 1;                       /* from now on this body moves when its owner's inputs say so */
    const int role = host_role(sv->h, x->conn);
    x->role = role == ROLE_ADMIN || role == ROLE_WARDEN ? (u8)role : ROLE_PLAYER;
    if (sv->cfg.owner && !memcmp(sv->cfg.owner, x->key, SEC_KEY)) x->role = ROLE_ADMIN;      /* whoever hosts is admin of it */
    guard_join(sv->g, (u32)slot, x->key, (guard_role)x->role);

    u8 buf[64];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_ENTER;
    proto_enter m = { .slot = (u32)slot, .tick = (u32)s->tick, .time = s->time };
    bits_uint(&b, &type, 0, 255);
    proto_enter_x(&b, &m);
    say(sv, x, PS_CONTROL, &b);
    info_to(sv, x);
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *o = &sv->sess[i];
        if (o->state != S_PLAYING) continue;
        roster(sv, x, o, 1);
        if (o != x) roster(sv, o, x, 1);
    }
    if (!sv->cfg.quiet) log_msg("server: %s joined as player %d", x->name, slot);
}

/* --- what clients say --- */

/* An admin's console line, carried out here on the real world */
static void admin_line(server *sv, session *x, const char *line) {
    char reply[PROTO_CHAT];
    snprintf(reply, sizeof reply, "Unknown: %s", line);
    line_to(sv, x, MAX_PLAYERS, CHAT_SERVER, reply);
    sv->n.admin++;
}

static rate_class class_of(u32 kind) {
    switch (kind) {
    case CMD_BUILD: case CMD_UPGRADE_PIECE: case CMD_REPAIR_PIECE: case CMD_REMOVE_PIECE: case CMD_LINK: case CMD_UNLINK: return RATE_BUILD;
    case CMD_MOVE_STACK: case CMD_DROP_STACK: case CMD_SELECT_HOTBAR: case CMD_QUICK_MOVE: case CMD_SORT_BAG: case CMD_ATTACH_PART: case CMD_DETACH_PART: return RATE_BAG;
    default: return RATE_ACT;
    }
}

/* 1 when the message was sound */
static int message(server *sv, session *x, const host_event *e) {
    bitio b = bits_reader(e->data, e->len);
    u32 type = 0;
    bits_uint(&b, &type, 0, 255);
    if (e->stream == CHAN_UNRELIABLE) {
        proto_input m = { 0 };
        if (type != PM_INPUT || x->state != S_PLAYING) return x->state != S_PLAYING;     /* a little early is no fault */
        proto_input_x(&b, &m);
        if (b.bad) return 0;
        for (int i = (int)m.count - 1; i >= 0; i--) {
            const u32 seq = m.seq - (u32)i;
            if (x->any_input && (i32)(seq - x->last_seq) <= 0) continue;                    /* had that one */
            if (x->q_count == SV_QUEUE) { x->q_head = (x->q_head + 1) % SV_QUEUE; x->q_count--; sv->n.inputs_late++; }
            const u32 at = (x->q_head + x->q_count++) % SV_QUEUE;
            x->q[at] = m.in[i]; x->q_seq[at] = seq;
            x->last_seq = seq; x->any_input = 1;
        }
        x->view = m.view;
        return 1;
    }
    switch (type) {
    case PM_HELLO: {
        proto_hello m = { 0 };
        proto_hello_x(&b, &m);
        if (b.bad || x->state != S_NEW || e->stream != PS_CONTROL) return 0;
        if (m.version != PROTO_VERSION) { host_kick(sv->h, x->conn, NET_VERSION, ""); return 1; }
        if (m.content != sv->content_hash) { host_kick(sv->h, x->conn, NET_CONTENT, ""); return 1; }
        snprintf(x->name, sizeof x->name, "%s", m.name[0] ? m.name : "Survivor");
        u8 buf[64];
        bitio w = bits_writer(buf, sizeof buf);
        u32 t = PM_WELCOME;
        proto_welcome out = { .seed = sv->s->seed, .version = PROTO_VERSION, .rules = sv->s->rules };
        bits_uint(&w, &t, 0, 255);
        proto_welcome_x(&w, &out);
        say(sv, x, PS_CONTROL, &w);
        x->state = S_WELCOMED;
        return 1;
    }
    case PM_READY: {
        proto_ready m = { 0 };
        proto_ready_x(&b, &m);
        if (b.bad || x->state != S_WELCOMED || e->stream != PS_CONTROL) return 0;
        if (m.terrain != sv->terrain_hash || m.layout != sv->layout_hash) { host_kick(sv->h, x->conn, NET_CONTENT, "the world came out differently on this machine"); return 1; }
        enter(sv, x);
        return 1;
    }
    case PM_CHAT: {
        proto_chat m = { 0 };
        proto_chat_x(&b, &m);
        if (b.bad || x->state != S_PLAYING || e->stream != PS_CONTROL || m.kind > CHAT_CREW) return 0;
        /* talk is rationed like everything else; a line too many is dropped, and said so */
        if (!m.text[0]) return 1;
        if (!guard_take_command(sv->g, x->slot, RATE_CHAT)) { line_to(sv, x, MAX_PLAYERS, CHAT_SERVER, "Not so fast."); return 1; }
        const u16 crew = crew_of(sv, x->slot);
        for (int i = 0; i < SV_SESSIONS; i++) {
            session *const o = &sv->sess[i];
            if (o->state != S_PLAYING) continue;
            if (m.kind == CHAT_CREW && o != x && (!crew || crew_of(sv, o->slot) != crew)) continue;
            line_to(sv, o, x->slot, m.kind, m.text);
        }
        sv->n.chat++;
        if (!sv->cfg.quiet) log_msg("chat: %s%s: %s", x->name, m.kind == CHAT_CREW ? " (crew)" : "", m.text);
        return 1;
    }
    case PM_ADMIN: {
        proto_admin m = { 0 };
        proto_admin_x(&b, &m);
        if (b.bad || x->state != S_PLAYING || e->stream != PS_CONTROL) return 0;
        if (!guard_take_command(sv->g, x->slot, RATE_CHAT)) return 1;
        if (x->role != ROLE_ADMIN) { line_to(sv, x, MAX_PLAYERS, CHAT_SERVER, "Only the server's admins can do that."); sv->n.admin_refused++; return 1; }
        admin_line(sv, x, m.line);
        return 1;
    }
    case PM_COMMAND: {
        sim_cmd m = { 0 };
        proto_cmd_x(&b, &m);
        if (b.bad || x->state != S_PLAYING || e->stream != PS_STATE) return 0;
        m.who = (u8)x->slot; m.trusted = 0;
        /* more than hands can do is dropped here; what the order asks for is judged by the simulation (sim_cmd_check) */
        if (!guard_take_command(sv->g, x->slot, class_of(m.kind)) || sv->cmd_count >= SV_CMDS) { sv->n.commands_refused++; return 1; }
        sv->cmds[sv->cmd_count++] = m;
        sv->n.commands++;
        return 1;
    }
    default: return 0;
    }
}

static void network_in(server *sv) {
    host_event e;
    host_update(sv->h);
    while (host_next(sv->h, &e)) {
        session *x = by_conn(sv, e.conn);
        switch (e.type) {
        case HOST_CONNECTED: {
            int at = 0;
            while (at < SV_SESSIONS && sv->sess[at].state) at++;
            const u8 *key = host_key(sv->h, e.conn);
            if (at == SV_SESSIONS || !key || x) { host_kick(sv->h, e.conn, NET_FULL, ""); break; }
            x = &sv->sess[at];
            *x = (session){ .state = S_NEW, .conn = e.conn, .since = sv->s->tick };
            memcpy(x->key, key, SEC_KEY);
            sv->by_host[e.conn & 4095] = (u16)(at + 1);
            break;
        }
        case HOST_DISCONNECTED: if (x) leave(sv, x); break;
        case HOST_MESSAGE:
            if (!x || message(sv, x, &e)) break;
            host_malformed(sv->h, e.conn);
            /* Who plays is the guard's to judge. Who has not come in yet holds a place others wait for: nonsense or dawdling ends it. */
            if (x->state != S_PLAYING && ++x->errors >= JOIN_ERRORS) host_kick(sv->h, e.conn, NET_KICKED, "");
            break;
        case HOST_DELIVERED: case HOST_LOST: if (x && x->state == S_PLAYING) snap_verdict(&x->snap, e.tag, e.type == HOST_DELIVERED); break;
        default: break;
        }
    }
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        if (x->state == S_FREE || x->state == S_PLAYING || sv->s->tick - x->since <= JOIN_TICKS) continue;
        host_kick(sv->h, x->conn, NET_TIMEOUT, "");
        x->since = sv->s->tick;
    }
}

/* --- inputs: every body moves by its owner's clock, as far as the guard lets it --- */

/* For the length of one attack the others stand where this player saw them: hits are worked out against the places
 * of players and creatures (combat.c: trace), so it is those that move, and nothing in the physics.
 * back < 0: look back as far as the guard allows, returns the ticks. back == 0: put everybody where they are now. */
static int look_back(server *sv, session *x, int back) {
    sim *const s = sv->s;
    const u32 now = (u32)s->tick;
    if (back < 0) {
        const float claimed = (i32)(now - x->view) > 0 ? (float)(now - x->view) * 1000 / SIM_HZ : 0;
        const float ms = guard_rewind_ms(claimed, x->rtt_ms, x->jitter_ms, 100);
        back = clampi((int)lroundf(ms * SIM_HZ / 1000), 0, SV_HISTORY - 1);
        if (!back || sv->cfg.no_rewind) return 0;
        sv->n.rewinds++;
        sv->n.rewind_ms_max = maxf(sv->n.rewind_ms_max, ms);
    }
    const vec3 *const players = sv->past_player[(now - (u32)back) % SV_HISTORY], *const creatures = sv->past_creature[(now - (u32)back) % SV_HISTORY];
    const vec3 here = s->players[x->slot].body.pos;
    for (u32 i = 0; i < (u32)s->player_top; i++) {
        player *const p = &s->players[i];
        if (i == x->slot || !player_active(s, i)) continue;
        /* whoever was moved by something else than walking in between (respawn, console) stays */
        if (back) { sv->kept_player[i] = p->body.pos; if (v3_dist(players[i], p->body.pos) < 20) p->body.pos = players[i]; }
        else p->body.pos = sv->kept_player[i];
    }
    for (u32 i = 0; i < sv->ctop; i++) {
        creature *const c = &s->creatures[i];
        if (back) {
            sv->moved[i] = c->used && v3_dist(c->body.pos, here) < 300 && v3_dist(creatures[i], c->body.pos) < 20;
            if (sv->moved[i]) { sv->kept_creature[i] = c->body.pos; c->body.pos = creatures[i]; }
        } else if (sv->moved[i] && c->used) c->body.pos = sv->kept_creature[i];
    }
    return back;
}

static void step(server *sv, session *x, sim_input in) {
    sim *const s = sv->s;
    const player *const p = &s->players[x->slot];
    int bad = 0;
    if (!isfinite(in.yaw)) { in.yaw = p->yaw; bad = 1; }
    if (!isfinite(in.pitch)) { in.pitch = p->pitch; bad = 1; }
    if (sim_input_clean(&in) || bad) sim_refuse(s, x->slot, CMD_NONE, REFUSE_VALUE);
    player_tick(s, x->slot, &in);
    /* a blow lands some ticks after the button, an arrow leaves when it is let go */
    const int back = (in.attack || x->last_in.attack || p->swing > 0 || p->draw != 0) && !p->life.dead ? look_back(sv, x, -1) : 0;
    weapon_tick(s, x->slot, &in);
    if (back) look_back(sv, x, 0);
    x->last_in = in;
    x->aim = in.aim;
}

static void inputs(server *sv) {
    sim *const s = sv->s;
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        if (x->state != S_PLAYING || !player_active(s, x->slot)) continue;
        const int events_before = s->event_count;
        /* Inputs come two to a packet. One a tick keeps the body moving evenly for those who watch it; what piles
         * up beyond a packet and a half is worked off at double and triple speed. */
        const int want = x->q_count <= 3 ? mini((int)x->q_count, 1) : x->q_count <= 6 ? 2 : 3;
        const int n = guard_take_inputs(sv->g, x->slot, want);
        for (int k = 0; k < n; k++) {
            step(sv, x, x->q[x->q_head]);
            x->done_seq = x->q_seq[x->q_head];
            x->q_head = (x->q_head + 1) % SV_QUEUE; x->q_count--;
            sv->n.inputs++;
        }
        if (n) x->silent = 0;
        else if (++x->silent > SILENT_TICKS) {
            /* Nothing for a quarter second: the body no longer waits in mid-air for its owner */
            const sim_input idle = { .yaw = s->players[x->slot].yaw, .pitch = s->players[x->slot].pitch };
            step(sv, x, idle);
            sv->n.inputs_idle++;
        }
        if (n > 1) for (int k = events_before; k < s->event_count; k++) x->backlog_hits += s->events[k].kind == EV_HIT_CREATURE ? s->events[k].who == x->slot : s->events[k].kind == EV_PLAYER_HURT && s->events[k].who != x->slot;
    }
}

/* --- what the guard gets to see --- */

static int sight(void *user, vec3 from, vec3 to) {
    const server *sv = user;
    ray_hit hit;
    const vec3 d = v3_sub(to, from);
    const float len = v3_len(d);
    return len < 0.5f || !phys_raycast(sv->s->phys, from, v3_mul(d, 1 / len), len - 0.3f, BODY_SOLID, PHYS_NONE, &hit);
}

static void watch(server *sv) {
    sim *const s = sv->s;
    const u32 now = (u32)s->tick;
    for (int i = 0; i < s->refusal_count; i++) {
        const sim_refusal *r = &s->refusals[i];
        if (r->who < MAX_PLAYERS && !r->late) guard_report(sv->g, r->who, r->reason == REFUSE_FLOOD ? EVI_FLOOD : EVI_IMPOSSIBLE, 1);
    }
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        if (x->state != S_PLAYING) continue;
        const player *const p = &s->players[x->slot];
        const vec3 eye = player_eye(s, x->slot);
        if ((now + x->slot) % SIM_HZ == 0) {
            host_stats st;
            if (!host_get_stats(sv->h, x->conn, &st)) {
                x->rtt_ms = st.chan.rtt_ms; x->jitter_ms = st.chan.rtt_var_ms;
                if (st.chan.malformed > x->malformed) { guard_report(sv->g, x->slot, EVI_MALFORMED, (float)(st.chan.malformed - x->malformed)); x->malformed = st.chan.malformed; }
                if (st.chan.gap_longest > 300000) { guard_gap(sv->g, x->slot, (float)st.chan.gap_longest / 1000, x->backlog_hits); host_gap_reset(sv->h, x->conn); }
                x->backlog_hits = 0;
            }
        }
        if (!x->silent && !p->life.dead) {
            /* The body nearest to the crosshair, be it in sight or not */
            const vec3 dir = v3(-sinf(p->yaw) * cosf(p->pitch), sinf(p->pitch), -cosf(p->yaw) * cosf(p->pitch));
            aim_view v = { .yaw = p->yaw, .pitch = p->pitch, .eye = eye };
            float best = 0.35f;
            for (u32 k = 0; k < (u32)s->player_top; k++) {
                const player *o = &s->players[k];
                if (k == x->slot || !player_active(s, k) || o->life.dead) continue;
                const vec3 to = v3_sub(v3_add(o->body.pos, v3(0, 1.1f, 0)), eye);
                const float d = v3_len(to), off = d > 1 && d < 150 ? acosf(clampf(v3_dot(to, dir) / d, -1, 1)) : 9;
                if (off < best) { best = off; v.target = v3_add(eye, to); v.target_id = 1 + k; v.radius = 0.4f; }
            }
            for (u32 k = 0; k < (u32)s->creature_top; k++) {
                const creature *c = &s->creatures[k];
                if (!c->used || c->mode == CM_DEAD) continue;
                const float h = s->c->creatures[c->def].height;
                const vec3 to = v3_sub(v3_add(c->body.pos, v3(0, h * 0.5f, 0)), eye);
                const float d = v3_len(to), off = d > 1 && d < 150 ? acosf(clampf(v3_dot(to, dir) / d, -1, 1)) : 9;
                if (off < best) { best = off; v.target = v3_add(eye, to); v.target_id = 1000 + k; v.radius = maxf(s->c->creatures[c->def].radius, 0.2f); }
            }
            if (v.target_id) {
                v.visible = (u8)sight(sv, eye, v.target);
                sv->n.rays++;
                for (int k = 0; k < s->event_count; k++) {
                    const sim_event *e = &s->events[k];
                    if (e->who == x->slot && (e->kind == EV_SWING || e->kind == EV_SHOT)) v.fired = 1;
                    if (e->kind == EV_HIT_CREATURE && v.target_id == 1000 + e->index) v.hit = 1;
                    if (e->kind == EV_PLAYER_HURT && v.target_id == 1u + e->who) v.hit = 1;
                }
            }
            guard_aim(sv->g, x->slot, &v);
        }
        guard_decoy_tick(sv->g, x->slot, eye, sight, sv);
        if (guard_must_kick(sv->g, x->slot)) host_kick(sv->h, x->conn, NET_KICKED, "");
    }
    guard_notice note;
    while (guard_poll(sv->g, &note)) if (!sv->cfg.quiet) log_msg("guard: player id %u in slot %u: verdict %u (was %u)", note.id, note.slot, note.verdict, note.before);
}

/* --- telling the clients --- */

static int small_sound(u32 kind) { return kind == EV_FOOTSTEP || kind == EV_JUMP || kind == EV_LAND || kind == EV_SPLASH; }

static void events_out(server *sv) {
    sim *const s = sv->s;
    for (int k = 0; k < s->event_count; k++) if (s->events[k].kind == EV_PLAYER_HURT && s->events[k].who < MAX_PLAYERS) sv->hurt[s->events[k].who]++;
    if (!s->event_count) return;
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        if (x->state != S_PLAYING || !x->any_input) continue;
        const vec3 here = s->players[x->slot].body.pos;
        u8 buf[3800];
        bitio b = { 0 };
        u32 count = 0;
        u64 count_at = 0;     /* the count is a whole byte, so that writing it again at the end touches nothing else */
        /* Steps and jumps of others: in a crowd only the nearest few are heard, the rest would be noise on the line too */
        float near[SMALL_SOUNDS + 1];
        int sounds = 0;
        for (int k = 0; k < s->event_count; k++) {
            const sim_event *e = &s->events[k];
            if (!small_sound(e->kind) || e->who == x->slot || !sim_event_for(s, e, x->slot)) continue;
            float d = v3_dist(e->pos, here);
            for (int n = 0; n < mini(sounds, SMALL_SOUNDS); n++) if (d < near[n]) { const float t = near[n]; near[n] = d; d = t; }
            if (sounds < SMALL_SOUNDS) near[sounds] = d;
            sounds++;
        }
        const float hear = sounds > SMALL_SOUNDS ? near[SMALL_SOUNDS - 1] : 1e9f;
        int small_left = SMALL_SOUNDS;
        for (int k = 0; k <= s->event_count; k++) {
            const sim_event *e = k < s->event_count ? &s->events[k] : 0;
            if (e) {
                if (!sim_event_for(s, e, x->slot)) continue;
                /* its own steps the client plays itself, at once */
                if (e->who == x->slot && small_sound(e->kind)) continue;
                if (small_sound(e->kind) && (v3_dist(e->pos, here) > hear || small_left-- <= 0)) continue;
                /* what somebody out of sight does is heard close by only */
                if (e->who < MAX_PLAYERS && e->who != x->slot && e->to != x->slot && !x->see.see_player[e->who] && v3_dist(e->pos, here) > INTEREST_NEAR) continue;
            }
            if (count && (!e || count == PROTO_EVENTS || bits_size(&b) > sizeof buf - 160)) {
                const bitio end = b;
                b.at = count_at; bits_uint(&b, &count, 0, 255); b.at = end.at;
                say(sv, x, PS_EVENTS, &b);
                sv->n.event_bytes += bits_size(&b);
                count = 0;
            }
            if (!e) break;
            if (!count) { u32 type = PM_EVENTS, one = 1; b = bits_writer(buf, sizeof buf); bits_uint(&b, &type, 0, 255); count_at = b.at; bits_uint(&b, &one, 0, 255); }
            sim_event copy = *e;
            copy.to = (u16)x->slot;
            proto_event_x(&b, &copy);
            count++;
        }
    }
}

static u32 piece_hash(const piece *p) {
    if (!p->used) return 1;
    u64 h = hash_bytes(&p->pos, sizeof p->pos, p->def);
    h = hash_bytes(&p->yaw, sizeof p->yaw, h); h = hash_bytes(&p->hp, sizeof p->hp, h);
    const u32 rest = (u32)p->open | (u32)p->on << 8 | (u32)p->owner << 16 | (u32)(p->stability * 16) << 24;
    return (u32)hash_bytes(&rest, sizeof rest, h) | 2;
}

/* News of pieces goes to those within INTEREST_PIECES of them, also the news that one is gone: who is far away learns
 * it on coming back, by where the piece stood that he was told of. */
static void pieces_out(server *sv, session *x) {
    sim *const s = sv->s;
    const vec3 here = s->players[x->slot].body.pos;
    u8 buf[1100];
    bitio b = { 0 };
    u32 count = 0, bytes = 0;
    piece_known was[PROTO_PIECES]; u16 which[PROTO_PIECES];
    u64 count_at = 0;
    for (int i = 0; i <= sv->piece_top && bytes < 65536; i++) {
        const piece *p = i < sv->piece_top ? &s->pieces[i] : 0;
        piece_known *const k = p ? &x->piece_seen[i] : 0;
        int tell_piece = 0, gone = 0;
        if (p) {
            if (k->rev == sv->piece_rev[i]) continue;
            const float old = k->rev && k->x != NO_PIECE ? hypotf((float)k->x / 8 - here.x, (float)k->z / 8 - here.z) : 1e9f;
            tell_piece = p->used && hypotf(p->pos.x - here.x, p->pos.z - here.z) <= INTEREST_PIECES;
            gone = !tell_piece && old <= INTEREST_PIECES;       /* the one it knows is no more; what took its number is far away or nothing */
            if (!tell_piece && !gone) continue;
        }
        if (count && (!p || count == PROTO_PIECES)) {
            const bitio end = b;
            b.at = count_at; bits_uint(&b, &count, 0, 255); b.at = end.at;
            if (b.bad || out(sv, x, PS_STATE, b.data, (u32)bits_size(&b), 0)) {
                /* its queue is full: these stay untold and come with the next round */
                for (u32 n = 0; n < count; n++) x->piece_seen[which[n]] = was[n];
                return;
            }
            bytes += (u32)bits_size(&b); sv->n.piece_bytes += bits_size(&b);
            count = 0;
        }
        if (!p) break;
        if (!count) { u32 type = PM_PIECES, one = 1; b = bits_writer(buf, sizeof buf); bits_uint(&b, &type, 0, 255); count_at = b.at; bits_uint(&b, &one, 0, 255); }
        net_piece m = { .index = (u32)i };
        if (tell_piece) m = (net_piece){ .index = (u32)i, .used = 1, .open = p->open, .on = p->on, .owner = (u8)mini(p->owner, 255), .def = p->def, .pos = p->pos, .yaw = p->yaw, .hp = p->hp, .stability = p->stability };
        proto_piece_x(&b, &m, 0);
        which[count] = (u16)i; was[count] = *k;
        /* reliable: once handed over it arrives, or the connection ends */
        *k = tell_piece ? (piece_known){ sv->piece_rev[i], (i16)lroundf(clampf(p->pos.x, -4000, 4000) * 8), (i16)lroundf(clampf(p->pos.z, -4000, 4000) * 8) }
                        : (piece_known){ p->used ? 0 : sv->piece_rev[i], NO_PIECE, 0 };
        count++;
    }
}

static void tell(server *sv) {
    sim *const s = sv->s;
    const u32 now = (u32)s->tick;
    /* Every entity is put into wire form once, whoever gets it */
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        sv->cache.players[i].used = 0;
        if (!player_active(s, i)) continue;
        net_actor a;
        snap_actor_of_player(s, i, &a);
        const session *o = of(sv, i);
        if (o && o->aim) a.flags |= ACT_AIM;
        a.anim = sv->hurt[i] & 15;
        snap_wire_make(&sv->cache.players[i], &a, NK_PLAYER);
    }
    sv->ctop = (u32)clampi(maxi((int)sv->ctop, s->creature_top), 0, MAX_CREATURES);
    for (u32 i = 0; i < sv->ctop; i++) {
        sv->cache.creatures[i].used = 0;
        if (!s->creatures[i].used) continue;
        net_actor a;
        snap_actor_of_creature(s, i, &a);
        snap_wire_make(&sv->cache.creatures[i], &a, NK_CREATURE);
    }
    if (now % 6 == 0) {
        sv->piece_top = maxi(sv->piece_top, s->piece_top);
        for (int i = 0; i < sv->piece_top; i++) {
            const u32 h = piece_hash(&s->pieces[i]);
            if (h != sv->piece_hash[i]) { sv->piece_hash[i] = h; if (!++sv->piece_rev[i]) sv->piece_rev[i] = 1; }
        }
    }
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        /* Its first input shows that it knows which body is its own. Until then it would throw away what we send,
         * while the transport reports it delivered. */
        if (x->state != S_PLAYING || !x->any_input || !player_active(s, x->slot)) continue;
        if ((now + x->slot * 7) % 30 == 0) pieces_out(sv, x);
        if ((now + x->slot) % PROTO_SNAP_TICKS) continue;
        x->ctop = (u32)maxi((int)x->ctop, (int)sv->ctop);
        if ((now + x->slot) % (2 * PROTO_SNAP_TICKS) == 0) { const u64 before = x->see.rays; interest_update(&x->see, s, x->slot, now, RAY_TARGETS, x->ctop); sv->n.rays += x->see.rays - before; }

        /* A decoy is a creature like any other on the wire: a number no real one has, a kind, a walk */
        const guard_decoy *d = guard_decoy_of(sv->g, x->slot);
        if (d && !x->decoy_on) {
            /* the number the next real creature would get: any other would give it away */
            for (u32 k = 0; k < MAX_CREATURES && !x->decoy_on; k++) if (!s->creatures[k].used && !x->snap.creatures[k].known) { x->decoy_index = k; x->decoy_on = 1; x->decoy_prev = d->pos; }
        }
        if (x->decoy_on && (!d || s->creatures[x->decoy_index].used)) x->decoy_on = 0;
        if (x->decoy_on) x->ctop = (u32)maxi((int)x->ctop, (int)x->decoy_index + 1);
        if (x->decoy_on) {
            net_actor a = { .pos = d->pos, .vel = v3_mul(v3_sub(d->pos, x->decoy_prev), (float)SIM_HZ / PROTO_SNAP_TICKS), .yaw = d->yaw,
                            .def = (u16)(d->look % maxi(s->c->creature_count, 1)), .flags = ACT_GROUNDED, .anim = 1 };
            for (int k = 0; k < WEAR_COUNT; k++) a.worn[k] = NONE16;
            x->decoy_prev = d->pos;
            snap_wire_make(&x->decoy, &a, NK_CREATURE);
        }

        u8 pkt[CHAN_MAX_UNRELIABLE];
        u32 tag = 0;
        const snap_job job = { .s = s, .cache = &sv->cache, .see = &x->see, .who = x->slot, .tick = now, .ack = x->done_seq,
                               .decoy = x->decoy_on ? &x->decoy : 0, .decoy_index = x->decoy_index, .creatures = x->ctop,
                               .budget = clampi(mini(host_budget(sv->h, x->conn), DOWN_BYTES * PROTO_SNAP_TICKS / SIM_HZ - PACKET_COST - (int)x->other_bytes), 200, 1100) };
        x->other_bytes = 0;
        const int len = snap_build(&x->snap, &job, pkt, sizeof pkt, &tag);
        if (len > 0 && !out(sv, x, CHAN_UNRELIABLE, pkt, (u32)len, tag)) { sv->n.snapshots++; sv->n.snapshot_bytes += (u64)len; }
        else if (len > 0) snap_verdict(&x->snap, tag, 0);
    }
}

void server_tick(server *sv) {
    sim *const s = sv->s;
    network_in(sv);
    guard_tick(sv->g);
    if (sv->s->tick % (5 * SIM_HZ) == 0) pings(sv);
    sim_tick(s, 0, 0, sv->cmds, sv->cmd_count);
    sv->cmd_count = 0;
    inputs(sv);
    const u32 now = (u32)s->tick;
    for (u32 i = 0; i < MAX_PLAYERS; i++) sv->past_player[now % SV_HISTORY][i] = s->players[i].body.pos;
    for (u32 i = 0; i < (u32)s->creature_top; i++) sv->past_creature[now % SV_HISTORY][i] = s->creatures[i].body.pos;
    watch(sv);
    events_out(sv);
    tell(sv);
    host_flush(sv->h);
    sv->n.ticks++;
}

server *server_create(const server_config *cfg) {
    server *const sv = calloc(1, sizeof *sv);
    if (!sv) die("out of memory");
    sv->cfg = *cfg;
    sv->cfg.host.listen = 1;
    snprintf(sv->note, sizeof sv->note, "%s", cfg->note ? cfg->note : "");
    sv->cfg.note = 0;
    proto_app_hash(cfg->c, sv->cfg.host.app_hash);
    sv->h = host_create(&sv->cfg.host);
    if (!sv->h) { free(sv); return 0; }
    sv->s = cfg->world ? cfg->world : sim_create(cfg->c, cfg->seed);
    sim *const s = sv->s;
    /* Dice that nobody can work out from the seed every client is given */
    u64 secret[2];
    sec_random(secret, sizeof secret);
    if (cfg->secret) { secret[0] = cfg->secret; secret[1] = hash_u32((u32)cfg->secret); }
    sim_go_online(s);
    sim_set_secret(s, secret[0]);
    s->rules.pvp = cfg->rules.pvp; s->rules.raze = cfg->rules.raze;
    sv->g = guard_create(secret[1], cfg->guard);
    /* The character the world was made with waits for its owner */
    if (cfg->owner) memcpy(s->players[0].id, cfg->owner, SEC_KEY);
    for (u32 i = 0; i < MAX_PLAYERS; i++) { sim_player_leave(s, i); sv->of_player[i] = -1; }
    sv->content_hash = proto_content_hash(cfg->c);
    sv->terrain_hash = proto_terrain_hash(s->ground);
    sv->layout_hash = proto_layout_hash(s->layout);
    sv->sess = calloc(SV_SESSIONS, sizeof *sv->sess);
    sv->past_player = calloc(SV_HISTORY, sizeof *sv->past_player);
    sv->past_creature = calloc(SV_HISTORY, sizeof *sv->past_creature);
    if (!sv->sess || !sv->past_player || !sv->past_creature || !sv->g) die("out of memory");
    return sv;
}

void server_destroy(server *sv) {
    if (!sv) return;
    for (int i = 0; i < SV_SESSIONS; i++) free(sv->sess[i].piece_seen);
    host_destroy(sv->h);
    guard_destroy(sv->g);
    sim_destroy(sv->s);
    free(sv->sess); free(sv->past_player); free(sv->past_creature);
    free(sv);
}
