#include "net/server.h"
#include "net/admin.h"
#include "net/folk.h"
#include <stdio.h>
#include <stdlib.h>

/* What one client may be sent in a second, with everything: 25 kB with IP and UDP in front (docs/net_protocol.md) */
enum { DOWN_BYTES = 22000, PACKET_COST = 70 /* sealing, channel header, IPv4, UDP */, SMALL_SOUNDS = 2 /* of others, per tick */ };
enum { JOIN_TICKS = SERVER_JOIN_SECONDS * SIM_HZ, JOIN_ERRORS = 3 };
enum { SV_BANS = 1024, SV_FRESH = 1024 };
enum { SV_SESSIONS = MAX_PLAYERS + 32, SV_QUEUE = 32, SV_HISTORY = 16, SV_CMDS = 1024, SILENT_TICKS = 15, RAY_TARGETS = 12,
       S_FREE = 0, S_NEW, S_WELCOMED, S_PLAYING };
static_assert(SV_HISTORY * 1000 / SIM_HZ >= GUARD_REWIND_MS, "the past kept must cover the furthest look back");
static_assert((int)MAX_PLAYERS <= (int)GUARD_SLOTS && (int)MAX_PLAYERS <= (int)NK_INDEX && (int)MAX_CREATURES <= (int)NK_INDEX + 1, "numbering");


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
    things_seen things;             /* up to where it knows each square of the map */
    folk_seen folk;                 /* and whom it knows */
    u16 crew_told; u8 thrown;       /* thrown: the server put it out, the body does not stay */
    own_seen own;                   /* what it was told of its own bag and the like */
    stock_told stock; u8 stock_due; /* and of the chests it draws on. due: it gave an order, or there is more to tell */
    u8 catching, settled;           /* a square new to it is on its way; it was told once that all is there */
    u8 shots_after; u32 shots_turn;
    u8 fought[MAX_CREATURES / 8], vital[MAX_CREATURES / 8];   /* creatures it hit and still knows of; those whose health it is told */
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
    int case_lost;
    folk *folk;
    u8 id_key[16];                  /* makes the numbers players are known by to each other: the same for a key as long as the server's own key stays */
    struct { u8 listed, role, away; u64 id; char name[PROTO_NAME]; } body[MAX_PLAYERS];   /* whose body stands in a slot: connected, or left a moment ago */
    struct { u8 key[SEC_KEY]; char name[PROTO_NAME]; } ban[SV_BANS]; int ban_count;
    struct { u64 from; u64 since; u32 count; } fresh[SV_FRESH];       /* new keys by address: since in ticks */
    u64 content_hash, terrain_hash, layout_hash;
    session *sess;
    u16 by_host[4096];
    i16 of_player[MAX_PLAYERS];
    char note[PROTO_NOTE];
    snap_cache cache;
    vec3 (*past_player)[MAX_PLAYERS], (*past_creature)[MAX_CREATURES], kept_player[MAX_PLAYERS], kept_creature[MAX_CREATURES];
    things *th;
    own_graves *graves;
    u8 moved[MAX_CREATURES];
    u32 ctop;                       /* the most creature slots the world ever used: nobody looks further */
    sim_cmd cmds[SV_CMDS]; int cmd_count;
    server_stats n;
};

sim *server_sim(server *sv) { return sv->s; }
host *server_host(server *sv) { return sv->h; }
guard *server_guard(server *sv) { return sv->g; }
static session *of(const server *sv, u32 who) { return who < MAX_PLAYERS && sv->of_player[who] >= 0 ? &sv->sess[sv->of_player[who]] : 0; }
host_conn server_conn(const server *sv, u32 who) { const session *x = of(sv, who); return x ? x->conn : 0; }
u32 server_input_done(const server *sv, u32 who) { const session *x = of(sv, who); return x ? x->done_seq : 0; }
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
static u16 crew_of(const server *sv, u32 slot) { const u32 p = person_of(sv->s, slot); return p < MAX_PEOPLE ? sv->s->people[p].crew : 0; }
static u64 id_of(const server *sv, const u8 key[SEC_KEY]) { const u64 id = sec_hash64(sv->id_key, key, SEC_KEY); return id ? id : 1; }

/* The list's line for a slot: whoever is connected to it, or whose body still stands there, or nobody */
static void roster(server *sv, session *to, u32 slot) {
    u8 buf[80];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_ROSTER;
    const session *const about = of(sv, slot);
    proto_roster m = { .slot = slot, .here = sv->body[slot].listed, .role = sv->body[slot].role, .away = sv->body[slot].away, .crew = crew_of(sv, slot), .ping_ms = about ? (u16)clampf(about->rtt_ms, 0, 4095) : 0,
                       .person = (u16)person_of(sv->s, slot), .id = sv->body[slot].id };
    snprintf(m.name, sizeof m.name, "%s", sv->body[slot].name);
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
    m.stay = 30; m.stay_fight = 300;        /* people.c: LINGER and FIGHT */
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

/* --- who may not come --- */

static int banned(const server *sv, const u8 key[SEC_KEY]) {
    for (int i = 0; i < sv->ban_count; i++) if (!memcmp(sv->ban[i].key, key, SEC_KEY)) return i;
    return -1;
}
/* One per line: the key, then the name it went by, which is for the reader and may say anything */
static void bans_load(server *sv) {
    FILE *const f = sv->cfg.ban_file ? fopen(sv->cfg.ban_file, "r") : 0;
    char line[160];
    while (f && fgets(line, sizeof line, f) && sv->ban_count < SV_BANS) {
        char hex[65] = { 0 }, name[PROTO_NAME] = { 0 };
        if (sscanf(line, "%64s %23[^\n]", hex, name) < 1 || strlen(hex) != 64 || sec_key_parse(hex, sv->ban[sv->ban_count].key)) continue;
        if (banned(sv, sv->ban[sv->ban_count].key) >= 0) continue;
        snprintf(sv->ban[sv->ban_count++].name, PROTO_NAME, "%s", name);
    }
    if (f) fclose(f);
}
static void bans_save(server *sv) {
    char temp[700];
    if (!sv->cfg.ban_file || snprintf(temp, sizeof temp, "%s.tmp", sv->cfg.ban_file) >= (int)sizeof temp) return;
    FILE *const f = fopen(temp, "w");
    if (!f) { log_msg("server: %s cannot be written", temp); return; }
    for (int i = 0; i < sv->ban_count; i++) {
        char hex[65], name[PROTO_NAME];
        sec_key_text(sv->ban[i].key, hex);
        snprintf(name, sizeof name, "%s", sv->ban[i].name);
        for (char *c = name; *c; c++) if ((u8)*c < 32) *c = ' ';
        fprintf(f, "%s %s\n", hex, name);
    }
    if (fclose(f) || rename(temp, sv->cfg.ban_file)) log_msg("server: %s cannot be written", sv->cfg.ban_file);
}
static void bans_to(server *sv, session *to) {
    for (int at = 0; at == 0 || at < sv->ban_count; at += PROTO_BANS) {
        u8 buf[PROTO_BANS * (PROTO_NAME + 10) + 16];
        bitio b = bits_writer(buf, sizeof buf);
        u32 type = PM_BANS;
        proto_bans m = { .first = !at, .count = (u32)mini(sv->ban_count - at, PROTO_BANS) };
        for (u32 i = 0; i < m.count; i++) { m.ban[i].id = id_of(sv, sv->ban[at + (int)i].key); snprintf(m.ban[i].name, PROTO_NAME, "%s", sv->ban[at + (int)i].name); }
        bits_uint(&b, &type, 0, 255);
        proto_bans_x(&b, &m);
        say(sv, to, PS_CONTROL, &b);
    }
}
static void bans_changed(server *sv) {
    bans_save(sv);
    for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING && sv->sess[i].role == ROLE_ADMIN) bans_to(sv, &sv->sess[i]);
}
/* Keys cost nothing, and each that builds something takes one of the world's 4,096 records of people for good. So one
 * address brings in only so many strangers a day. Whoever was here before is no stranger. */
static int newcomer_ok(server *sv, const session *x) {
    const net_addr *const a = host_addr(sv->h, x->conn);
    u8 where[8] = { 0 };
    if (sv->cfg.newcomers <= 0 || !a) return 1;
    const u64 from = sec_hash64(sv->id_key, where, (size_t)net_addr_host(a, where)) | 1, day = 24ull * 3600 * SIM_HZ, now = sv->s->tick;
    int at = -1, spare = 0;
    for (int i = 0; i < SV_FRESH && at < 0; i++) {
        if (sv->fresh[i].from == from && now - sv->fresh[i].since < day) at = i;
        /* an empty line, else the one whose day began first */
        else if (sv->fresh[spare].from && (!sv->fresh[i].from || sv->fresh[i].since < sv->fresh[spare].since)) spare = i;
    }
    if (at < 0) { at = spare; sv->fresh[at] = (typeof(sv->fresh[at])){ .from = from, .since = now }; }
    if (sv->fresh[at].count >= (u32)sv->cfg.newcomers) { sv->n.newcomers_refused++; return 0; }
    sv->fresh[at].count++;
    return 1;
}

/* --- coming and going --- */

static int is_admin_key(const server *sv, const u8 key[SEC_KEY]) {
    if (sv->cfg.owner && !memcmp(sv->cfg.owner, key, SEC_KEY)) return 1;
    for (int i = 0; i < sv->cfg.admin_count; i++) if (!memcmp(sv->cfg.admins[i], key, SEC_KEY)) return 1;
    return 0;
}

static void roster_all(server *sv, u32 slot, const session *but) {
    for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING && &sv->sess[i] != but) roster(sv, &sv->sess[i], slot);
}
/* Put out by the server: no body stays behind to be poked at, and none to come back to within the minute */
static void throw_out(server *sv, session *x, int reason, const char *text) {
    x->thrown = 1;
    host_kick(sv->h, x->conn, reason, text);
}
static void leave(server *sv, session *x) {
    if (x->state == S_PLAYING) {
        sim *const s = sv->s;
        const u32 slot = x->slot;
        /* Whoever pulls the plug leaves the body standing for a while (people.c), so that leaving is no way out of a fight */
        if (x->thrown) sim_player_leave(s, slot); else sim_player_logout(s, slot);
        guard_leave(sv->g, slot);
        sv->of_player[slot] = -1;
        s->hold[slot] = 0;                       /* the simulation moves what stands there: it falls, it can be pushed */
        sv->body[slot].away = 1;
        if (!player_active(s, slot)) sv->body[slot].listed = 0;
        roster_all(sv, slot, x);
        if (!sv->cfg.quiet) log_msg("server: %s left", x->name);
    }
    sv->by_host[x->conn & 4095] = 0;
    memset(x, 0, sizeof *x);
}

static void enter(server *sv, session *x) {
    sim *const s = sv->s;
    if (banned(sv, x->key) >= 0) { host_kick(sv->h, x->conn, NET_BANNED, ""); return; }
    /* Known: back as they left, or into the body that still stands. New: a newcomer at the shore (people.c) */
    int known = 0;
    for (int p = 0; p < s->people_top && !known; p++) known = s->people[p].used && !memcmp(person_state(s, (u32)p)->id, x->key, SEC_KEY);
    if (!known && !newcomer_ok(sv, x)) { host_kick(sv->h, x->conn, NET_FULL, "too many new players from your address today"); return; }
    const int slot = sim_player_join(s, x->key, x->name);
    if (slot < 0) {
        int twice = 0;
        for (int i = 0; i < s->player_top && !twice; i++) twice = player_active(s, (u32)i) && !memcmp(s->players[i].id, x->key, SEC_KEY);
        host_kick(sv->h, x->conn, twice ? NET_BUSY : NET_FULL, twice ? "this character is still in the world" : "");
        return;
    }
    x->slot = (u32)slot;
    x->state = S_PLAYING;
    sv->of_player[slot] = (i16)(x - sv->sess);
    s->hold[slot] = 1;                       /* from now on this body moves when its owner's inputs say so */
    const int role = host_role(sv->h, x->conn);
    x->role = role == ROLE_ADMIN || role == ROLE_WARDEN ? (u8)role : ROLE_PLAYER;
    for (int i = 0; i < sv->cfg.warden_count; i++) if (!memcmp(sv->cfg.wardens[i], x->key, SEC_KEY)) x->role = ROLE_WARDEN;
    if (is_admin_key(sv, x->key)) x->role = ROLE_ADMIN;                         /* also whoever hosts it */
    guard_join(sv->g, (u32)slot, x->key, (guard_role)x->role);
    sv->body[slot] = (typeof(sv->body[slot])){ .listed = 1, .role = x->role, .id = id_of(sv, x->key) };
    snprintf(sv->body[slot].name, sizeof sv->body[slot].name, "%s", x->name);
    x->crew_told = crew_of(sv, (u32)slot);

    u8 buf[64];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_ENTER;
    proto_enter m = { .slot = (u32)slot, .tick = s->tick, .time = s->time };
    bits_uint(&b, &type, 0, 255);
    proto_enter_x(&b, &m);
    say(sv, x, PS_CONTROL, &b);
    info_to(sv, x);
    for (u32 i = 0; i < MAX_PLAYERS; i++) if (sv->body[i].listed) roster(sv, x, i);
    roster_all(sv, (u32)slot, x);
    if (x->role == ROLE_ADMIN) bans_to(sv, x);
    if (!sv->cfg.quiet) log_msg("server: %s joined as player %d", x->name, slot);
}

/* --- putting people out --- */

int server_kick(server *sv, u32 who, const char *why) {
    session *const x = of(sv, who);
    if (!x) return -1;
    throw_out(sv, x, NET_KICKED, why ? why : "");
    return 0;
}
/* 0 done, 1 was banned already, -1 no room or one of the admins */
static int ban_key(server *sv, const u8 key[SEC_KEY], const char *name) {
    sim *const s = sv->s;
    if (banned(sv, key) >= 0) return 1;
    if (sv->ban_count == SV_BANS || is_admin_key(sv, key)) return -1;
    memcpy(sv->ban[sv->ban_count].key, key, SEC_KEY);
    snprintf(sv->ban[sv->ban_count++].name, PROTO_NAME, "%s", name);
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        if (!player_active(s, i) || memcmp(s->players[i].id, key, SEC_KEY)) continue;
        session *const x = of(sv, i);
        if (x) { throw_out(sv, x, NET_BANNED, ""); continue; }
        /* the body they left standing a moment ago */
        sim_player_leave(s, i);
        sv->body[i].listed = 0;
        roster_all(sv, i, 0);
    }
    sv->n.bans++;
    bans_changed(sv);
    return 0;
}
/* The key behind a number players are known by: whoever is here, then whoever ever was */
static int key_of_id(server *sv, u64 id, u8 key[SEC_KEY], char name[PROTO_NAME]) {
    sim *const s = sv->s;
    for (u32 i = 0; i < MAX_PLAYERS; i++) if (player_active(s, i) && id_of(sv, s->players[i].id) == id) { memcpy(key, s->players[i].id, SEC_KEY); snprintf(name, PROTO_NAME, "%s", sv->body[i].name); return 1; }
    for (int p = 0; p < s->people_top; p++) {
        const player *const q = s->people[p].used ? person_state(s, (u32)p) : 0;
        if (q && id_of(sv, q->id) == id) { memcpy(key, q->id, SEC_KEY); snprintf(name, PROTO_NAME, "%s", s->people[p].name); return 1; }
    }
    return 0;
}
int server_ban(server *sv, u32 who) {
    if (who >= MAX_PLAYERS || !player_active(sv->s, who)) return -1;
    u8 key[SEC_KEY];
    memcpy(key, sv->s->players[who].id, SEC_KEY);
    return ban_key(sv, key, sv->body[who].name) < 0 ? -1 : 0;
}
int server_unban(server *sv, u64 id) {
    for (int i = 0; i < sv->ban_count; i++) if (id_of(sv, sv->ban[i].key) == id) {
        sv->ban[i] = sv->ban[--sv->ban_count];
        bans_changed(sv);
        return 0;
    }
    return -1;
}
int server_bans(const server *sv, u64 *ids, char (*names)[PROTO_NAME], int max) {
    const int n = mini(sv->ban_count, max);
    for (int i = 0; i < n; i++) { ids[i] = id_of(sv, sv->ban[i].key); memcpy(names[i], sv->ban[i].name, PROTO_NAME); }
    return n;
}
/* A case as the guard wrote it: numbers and fixed words only, whoever reads it may be a program that takes text for
 * orders (docs/cheating.md) */
static void case_to(server *sv, session *to, u32 id) {
    static _Thread_local proto_case m;
    u8 buf[PROTO_CASE + 16];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_CASE;
    if (!guard_case_json(sv->g, id, m.json, sizeof m.json)) return;
    bits_uint(&b, &type, 0, 255);
    proto_case_x(&b, &m);
    say(sv, to, PS_CONTROL, &b);
}

/* The lines that are about people, not about the world. 1: it was one of them, and `reply` says how it went.
 * Wardens may read the cases and nothing else. */
static int people_line(server *sv, session *x, const char *line, char *reply, size_t size) {
    char word[4][72] = { 0 };
    u8 key[SEC_KEY];
    char name[PROTO_NAME] = "";
    const int n = sscanf(line, "%71s %71s %71[^\n]", word[0], word[1], word[2]);
    const int admin = x->role == ROLE_ADMIN;
    char *end = word[1];
    const unsigned long long num = n >= 2 ? strtoull(word[1], &end, 10) : 0;
    const int numbered = n >= 2 && end != word[1] && !*end;
    if (n < 1) return 0;
    if (!strcmp(word[0], "cases")) {
        u32 ids[24];
        static const char *const words[] = { "clear", "suspect", "case", "proven" };
        const int count = guard_list(sv->g, VERDICT_SUSPECT, ids, COUNT(ids));
        int at = snprintf(reply, size, count ? "%d:" : "The guard has nobody in its books", count);
        for (int i = 0; i < count && at < (int)size - 24; i++) at += snprintf(reply + at, size - (size_t)at, " %u %s", ids[i], words[guard_find(sv->g, ids[i])->verdict & 3]);
        return 1;
    }
    if (!strcmp(word[0], "case")) {
        if (!numbered || !guard_find(sv->g, (u32)num)) snprintf(reply, size, "case NUMBER: one of those `cases` lists");
        else { case_to(sv, x, (u32)num); snprintf(reply, size, "Case %u sent", (u32)num); }
        return 1;
    }
    if (strcmp(word[0], "kick") && strcmp(word[0], "ban") && strcmp(word[0], "unban") && strcmp(word[0], "bans") && strcmp(word[0], "clear")) return 0;
    if (!admin) { snprintf(reply, size, "Only the server's admins can do that."); return 1; }
    if (!strcmp(word[0], "bans")) {
        int at = snprintf(reply, size, sv->ban_count ? "%d banned:" : "Nobody is banned", sv->ban_count);
        for (int i = 0; i < sv->ban_count && at < (int)size - 20; i++) at += snprintf(reply + at, size - (size_t)at, " %016llx", (unsigned long long)id_of(sv, sv->ban[i].key));
        return 1;
    }
    if (!strcmp(word[0], "clear")) {
        if (!numbered || !guard_find(sv->g, (u32)num)) snprintf(reply, size, "clear NUMBER: one of those `cases` lists");
        else { guard_clear(sv->g, (u32)num); snprintf(reply, size, "Case %u cleared", (u32)num); }
        return 1;
    }
    if (!strcmp(word[0], "kick")) {
        if (!numbered || num >= MAX_PLAYERS || !of(sv, (u32)num)) snprintf(reply, size, "kick PLACE [why]: nobody is connected in that place");
        else if (of(sv, (u32)num) == x) snprintf(reply, size, "That is you");
        else { server_kick(sv, (u32)num, word[2]); snprintf(reply, size, "Place %u was put out", (u32)num); }
        return 1;
    }
    /* whom: a place, the number players are known by (16 hex digits), or the key itself (64) */
    int found = 0;
    const size_t len = strlen(word[1]);
    if (numbered && len < 4) { if (num < MAX_PLAYERS && player_active(sv->s, (u32)num)) { memcpy(key, sv->s->players[num].id, SEC_KEY); snprintf(name, sizeof name, "%s", sv->body[num].name); found = 1; } }
    else if (len == 64) found = !sec_key_parse(word[1], key);
    else if (len == 16) { char *stop; const u64 id = strtoull(word[1], &stop, 16); found = !*stop && key_of_id(sv, id, key, name); if (!found && !*stop && !strcmp(word[0], "unban")) { snprintf(reply, size, server_unban(sv, id) ? "Nobody with that number is banned" : "Unbanned"); return 1; } }
    if (!found) { snprintf(reply, size, "%s PLACE, NUMBER (16 digits) or KEY (64 digits): nobody found", word[0]); return 1; }
    if (!strcmp(word[0], "ban")) {
        const int r = !memcmp(key, x->key, SEC_KEY) ? 2 : ban_key(sv, key, name);
        if (r) snprintf(reply, size, r == 2 ? "That is you" : r == 1 ? "Banned already" : "Admins are not banned, and the list holds %d", SV_BANS);
        else snprintf(reply, size, "Banned as %016llx", (unsigned long long)id_of(sv, key));
    } else snprintf(reply, size, server_unban(sv, id_of(sv, key)) ? "Not banned" : "Unbanned");
    return 1;
}

/* --- what clients say --- */

/* An admin's console line, carried out here on the real world */
static void admin_line(server *sv, session *x, const char *line) {
    char reply[PROTO_CHAT] = "";
    sim_cmd cmd;
    const int done = people_line(sv, x, line, reply, sizeof reply) ? 1 : x->role == ROLE_ADMIN ? admin_run(sv->s, x->slot, line, reply, sizeof reply, &cmd) : -1;
    if (done < 0) { snprintf(reply, sizeof reply, "Only the server's admins can do that."); sv->n.admin_refused++; }
    if (!done) snprintf(reply, sizeof reply, "The server does not know '%.60s'", line);
    if (done == 2) { if (sv->cmd_count < SV_CMDS) sv->cmds[sv->cmd_count++] = cmd; else snprintf(reply, sizeof reply, "Too much at once"); }
    line_to(sv, x, MAX_PLAYERS, CHAT_SERVER, reply);
    sv->n.admin++;
    if (!sv->cfg.quiet) log_msg("admin: %s: %s", x->name, line);
}

static rate_class class_of(u32 kind) {
    switch (kind) {
    case CMD_BUILD: case CMD_UPGRADE_PIECE: case CMD_REPAIR_PIECE: case CMD_REMOVE_PIECE: case CMD_LINK: case CMD_UNLINK: case CMD_LOCK: return RATE_BUILD;
    case CMD_MOVE_STACK: case CMD_DROP_STACK: case CMD_SELECT_HOTBAR: case CMD_QUICK_MOVE: case CMD_SORT_BAG: case CMD_ATTACH_PART: case CMD_DETACH_PART: return RATE_BAG;
    case CMD_EMOTE: return RATE_SHOW;                /* everybody around is told */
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
        proto_welcome out = { .seed = sv->s->seed, .version = PROTO_VERSION, .rules = sv->s->rules, .map = sv->s->ground->map, .gen = sv->s->ground->gen };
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
        if (!guard_take_command(sv->g, x->slot, RATE_CHAT)) {
            /* not passed on, and said so with how long to wait */
            u8 buf[8];
            bitio w = bits_writer(buf, sizeof buf);
            u32 back = PM_HUSH;
            proto_hush hush = { .tenths = (u32)clampf(guard_wait(sv->g, x->slot, RATE_CHAT) * 10 + 1, 1, 6000) };
            bits_uint(&w, &back, 0, 255);
            proto_hush_x(&w, &hush);
            say(sv, x, PS_CONTROL, &w);
            return 1;
        }
        const u16 mine = crew_of(sv, x->slot);
        for (int i = 0; i < SV_SESSIONS; i++) {
            session *const o = &sv->sess[i];
            if (o->state != S_PLAYING) continue;
            if (m.kind == CHAT_CREW && o != x && (!mine || crew_of(sv, o->slot) != mine)) continue;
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
        /* an admin's console may run a script; anybody else is answered as often as he may talk */
        if (x->role != ROLE_ADMIN && !guard_take_command(sv->g, x->slot, RATE_CHAT)) return 1;
        if (x->role == ROLE_PLAYER) { line_to(sv, x, MAX_PLAYERS, CHAT_SERVER, "Only the server's admins can do that."); sv->n.admin_refused++; return 1; }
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
        x->stock_due = 1;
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

/* How many ticks ago the others stood where this player sees them now, as far as the guard believes it */
static int view_age(const server *sv, const session *x, float *ms) {
    const u32 now = (u32)sv->s->tick;
    const float claimed = (i32)(now - x->view) > 0 ? (float)(now - x->view) * 1000 / SIM_HZ : 0;
    *ms = guard_rewind_ms(claimed, x->rtt_ms, x->jitter_ms, 100);
    return clampi((int)lroundf(*ms * SIM_HZ / 1000), 0, SV_HISTORY - 1);
}
/* For the length of one attack the others stand where this player saw them: hits are worked out against the places
 * of players and creatures (combat.c: trace), so it is those that move, and nothing in the physics.
 * back < 0: look back as far as the guard allows, returns the ticks. back == 0: put everybody where they are now. */
static int look_back(server *sv, session *x, int back) {
    sim *const s = sv->s;
    const u32 now = (u32)s->tick;
    if (back < 0) {
        float ms;
        back = view_age(sv, x, &ms);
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

/* Everybody whom look_back moved stands where they were `back` ticks ago */
static void look_at_tick(server *sv, const session *x, int back) {
    sim *const s = sv->s;
    const u32 at = ((u32)s->tick - (u32)back) % SV_HISTORY;
    for (u32 i = 0; i < (u32)s->player_top; i++) if (i != x->slot && player_active(s, i) && v3_dist(sv->past_player[at][i], sv->kept_player[i]) < 20) s->players[i].body.pos = sv->past_player[at][i];
    for (u32 i = 0; i < sv->ctop; i++) if (sv->moved[i] && s->creatures[i].used) s->creatures[i].body.pos = sv->past_creature[at][i];
}
/* What was just shot is as old as what its shooter saw. It flies through the ticks since then at once, past everybody
 * where they were in each of them, and from there on with the world. Else only the muzzle would be in the past, and a
 * bullet would miss whoever walks. */
static void shots_catch_up(server *sv, const session *x, int back) {
    sim *const s = sv->s;
    int flying = s->launched_count;
    for (int ago = back; ago > 0 && flying; ago--) {
        look_at_tick(sv, x, ago);
        flying = 0;
        for (int i = 0; i < s->launched_count; i++) flying += sim_shot_step(s, s->launched[i]);
    }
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
    s->launched_count = 0;
    weapon_tick(s, x->slot, &in);
    if (back) { shots_catch_up(sv, x, back); look_back(sv, x, 0); }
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
            /* The body nearest to the crosshair, be it in sight or not, where this player sees it: held against where it
             * stands by now, perfect aim at somebody walking looks like a miss */
            float ms;
            const int back = sv->cfg.no_rewind ? 0 : view_age(sv, x, &ms);
            const vec3 *const players = sv->past_player[(now - (u32)back) % SV_HISTORY], *const creatures = sv->past_creature[(now - (u32)back) % SV_HISTORY];
            const vec3 dir = v3(-sinf(p->yaw) * cosf(p->pitch), sinf(p->pitch), -cosf(p->yaw) * cosf(p->pitch));
            aim_view v = { .yaw = p->yaw, .pitch = p->pitch, .eye = eye };
            float best = 0.35f;
            for (u32 k = 0; k < (u32)s->player_top; k++) {
                const player *o = &s->players[k];
                if (k == x->slot || !player_active(s, k) || o->life.dead) continue;
                const vec3 stood = back && v3_dist(players[k], o->body.pos) < 20 ? players[k] : o->body.pos, to = v3_sub(v3_add(stood, v3(0, 1.1f, 0)), eye);
                const float d = v3_len(to), off = d > 1 && d < 150 ? acosf(clampf(v3_dot(to, dir) / d, -1, 1)) : 9;
                if (off < best) { best = off; v.target = v3_add(eye, to); v.target_id = 1 + k; v.radius = 0.4f; }
            }
            for (u32 k = 0; k < (u32)s->creature_top; k++) {
                const creature *c = &s->creatures[k];
                if (!c->used || c->mode == CM_DEAD) continue;
                const float h = s->c->creatures[c->def].height;
                const vec3 stood = back && k < sv->ctop && v3_dist(creatures[k], c->body.pos) < 20 ? creatures[k] : c->body.pos, to = v3_sub(v3_add(stood, v3(0, h * 0.5f, 0)), eye);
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
        if (guard_must_kick(sv->g, x->slot)) throw_out(sv, x, NET_KICKED, "");
    }
    guard_notice note;
    while (guard_poll(sv->g, &note)) {
        static const char *const words[] = { "clear", "suspect", "case", "proven" };
        const int grave = note.verdict >= VERDICT_CASE && note.verdict > note.before;
        if (grave || !sv->cfg.quiet) log_msg("guard: player id %u in slot %u is %s (was %s)", note.id, note.slot, words[note.verdict & 3], words[note.before & 3]);
        if (!grave) continue;
        sv->n.cases++;
        /* Numbers and fixed words only: whoever reads this may be a program that takes text for orders (docs/cheating.md) */
        char text[2048];
        if (sv->cfg.case_file && guard_case_json(sv->g, note.id, text, sizeof text)) {
            FILE *f = fopen(sv->cfg.case_file, "a");
            if (f) { fprintf(f, "%s\n", text); fclose(f); }
            else if (!sv->case_lost++) log_msg("guard: %s cannot be written", sv->cfg.case_file);
        }
        snprintf(text, sizeof text, "guard: player id %u in place %u is %s", note.id, note.slot, words[note.verdict & 3]);
        for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING && sv->sess[i].role != ROLE_PLAYER) { line_to(sv, &sv->sess[i], MAX_PLAYERS, CHAT_SERVER, text); case_to(sv, &sv->sess[i], note.id); }
    }
    if (sv->cfg.guard_file && s->tick % (5 * 60 * SIM_HZ) == 5 * 60 * SIM_HZ - 1) guard_save(sv->g, sv->cfg.guard_file);
}

/* --- telling the clients --- */

/* What the events of this tick mean for who is told what: a creature somebody hit is theirs to follow, and a death is
 * news for everybody. Only that it happened and how: never where */
static void news(server *sv) {
    sim *const s = sv->s;
    for (int k = 0; k < s->event_count; k++) {
        const sim_event *const e = &s->events[k];
        if (e->kind == EV_HIT_CREATURE && e->index < MAX_CREATURES) { session *const x = of(sv, e->who); if (x) x->fought[e->index >> 3] |= (u8)(1 << (e->index & 7)); }
        const u32 who = e->who, dead = person_of(s, who);
        if (e->kind != EV_PLAYER_DIED || who >= MAX_PLAYERS) continue;
        char text[PROTO_CHAT], name[PROTO_NAME];
        snprintf(name, sizeof name, "%s", sv->body[who].name[0] ? sv->body[who].name : dead < MAX_PEOPLE ? s->people[dead].name : "Somebody");
        harm_text(s, e->id, e->index, dead, name, text, sizeof text);
        if (!text[0]) snprintf(text, sizeof text, "%s died", name);
        for (int i = 0; i < SV_SESSIONS; i++) if (sv->sess[i].state == S_PLAYING && sv->sess[i].slot != who) line_to(sv, &sv->sess[i], MAX_PLAYERS, CHAT_SERVER, text);
        if (!sv->cfg.quiet) log_msg("server: %s", text);
    }
}
/* Whose health this client is told: of what is near, of what is after it, and of what it fights at any range. A decoy
 * goes by the same rule */
static void vital_update(server *sv, session *x, const guard_decoy *d) {
    const sim *const s = sv->s;
    const vec3 here = s->players[x->slot].body.pos;
    for (u32 i = 0; i < x->ctop; i++) {
        const creature *const c = &s->creatures[i];
        const u8 bit = (u8)(1 << (i & 7));
        int on;
        if (x->decoy_on && i == x->decoy_index) on = d && v3_dist(d->pos, here) < INTEREST_NEAR;
        else if (!c->used || !x->see.see_creature[i]) { on = 0; x->fought[i >> 3] &= (u8)~bit; }
        else on = (x->fought[i >> 3] & bit) || c->target == x->slot || v3_dist(c->body.pos, here) < INTEREST_NEAR;
        if (on) x->vital[i >> 3] |= bit; else x->vital[i >> 3] &= (u8)~bit;
    }
}

static int small_sound(u32 kind) { return kind == EV_FOOTSTEP || kind == EV_JUMP || kind == EV_LAND || kind == EV_SPLASH; }

static void events_out(server *sv) {
    sim *const s = sv->s;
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

/* What flies near this player, with every snapshot while there is anything; what lies still (mines, burning ground)
 * only every tenth time. Two empty lists follow the last shot, so that it is gone on the other side too. */
static_assert(8 + PROTO_SHOTS * 18 <= CHAN_MAX_UNRELIABLE, "a full list of shots fits one packet");
static void shots_out(server *sv, session *x, u32 now) {
    const sim *const s = sv->s;
    if (!s->projectile_top && !x->shots_after) return;
    static proto_shots m;
    float far[PROTO_SHOTS];
    const vec3 here = s->players[x->slot].body.pos;
    m.tick = now; m.all = ++x->shots_turn % 10 == 0; m.count = 0;
    for (int i = 0; i < s->projectile_top; i++) {
        const projectile *const p = &s->projectiles[i];
        if (!p->used) continue;
        const float d = v3_dist(p->pos, here);
        const int still = p->vel.x == 0 && p->vel.y == 0 && p->vel.z == 0;
        if (d > PROTO_SHOT_RANGE || (still && !m.all)) continue;
        u32 at = m.count;
        if (m.count == PROTO_SHOTS) { at = 0; for (u32 k = 1; k < PROTO_SHOTS; k++) if (far[k] > far[at]) at = k; if (far[at] <= d) continue; } else m.count++;
        far[at] = d;
        m.shot[at] = (net_shot){ .index = (u32)i, .kind = p->kind, .from_player = p->from_player, .owner = p->owner, .item = stack_empty(&p->thrown) ? NONE16 : p->thrown.item,
                                 .pos = p->pos, .vel = p->vel, .gravity = p->gravity };
    }
    if (m.count) x->shots_after = 2; else if (x->shots_after) x->shots_after--; else return;
    u8 buf[CHAN_MAX_UNRELIABLE];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_SHOTS;
    bits_uint(&b, &type, 0, 255);
    proto_shots_x(&b, &m, 0);
    if (b.bad || out(sv, x, CHAN_UNRELIABLE, buf, (u32)bits_size(&b), 0)) return;
    x->other_bytes += (u32)bits_size(&b) + PACKET_COST;      /* the snapshot that follows is that much smaller */
    sv->n.shot_bytes += bits_size(&b);
}

/* The things of the world go down the bulk stream, square by square */
typedef struct thing_out { server *sv; session *x; } thing_out;
static int thing_send(void *ctx, const u8 *data, u32 len) {
    const thing_out *const o = ctx;
    const u32 before = o->x->other_bytes;
    const int refused = out(o->sv, o->x, PS_BULK, data, len, 0);
    /* a square that is new to it is a download: the line's own pace holds it, the snapshots keep their share */
    if (o->x->catching) o->x->other_bytes = before;
    return refused;
}

static int folk_send_(void *ctx, const u8 *data, u32 len) { const thing_out *const o = ctx; return out(o->sv, o->x, PS_STATE, data, len, 0); }
/* Where the people of one's crew are, wherever that is: a crew shares its map */
static void mates_to(server *sv, session *x) {
    const sim *const s = sv->s;
    const crew *const c = x->crew_told <= MAX_CREWS && s->crews[x->crew_told - 1].used ? &s->crews[x->crew_told - 1] : 0;
    proto_mates m = { 0 };
    for (int i = 0; c && i < c->count && m.count < CREW_SIZE; i++) {
        const u32 slot = person_slot(s, c->member[i]);
        if (slot >= MAX_PLAYERS || slot == x->slot) continue;
        m.slot[m.count] = (u8)slot; m.pos[m.count++] = s->players[slot].body.pos;
    }
    u8 buf[16 + CREW_SIZE * 6];
    bitio b = bits_writer(buf, sizeof buf);
    u32 type = PM_MATES;
    bits_uint(&b, &type, 0, 255);
    proto_mates_x(&b, &m);
    if (!b.bad) out(sv, x, CHAN_UNRELIABLE, b.data, (u32)bits_size(&b), 0);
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
    for (int i = 0; i < SV_SESSIONS; i++) {
        session *const x = &sv->sess[i];
        /* Its first input shows that it knows which body is its own. Until then it would throw away what we send,
         * while the transport reports it delivered. */
        if (x->state != S_PLAYING || !x->any_input || !player_active(s, x->slot)) continue;
        if ((now + x->slot) % 3 == 1) {
            static own_seen next;
            u8 msg[8192];
            const u32 len = own_make(s, x->slot, sv->graves, &x->own, &next, msg, sizeof msg);
            if (len && !out(sv, x, PS_STATE, msg, len, 0)) { x->own = next; sv->n.own_bytes += len; for (int k = 0; k < OWN_PARTS; k++) sv->n.own_parts[k] += (((msg[1] | (u32)msg[2] << 8) & OWN_ALL) + 1) >> k & 1; }
            else if (!len) x->own = next;
            /* Five times a second is enough for what others do to the chests, one's own orders show at once */
            if (x->stock_due || (now + x->slot) % 12 == 1) {
                static stock_told stock;
                int more = 0;
                const u32 n = own_stock_make(s, x->slot, &x->stock, &stock, msg, 4096, &more);
                if (n && !out(sv, x, PS_STATE, msg, n, 0)) { x->stock = stock; sv->n.own_bytes += n; sv->n.own_parts[12]++; } else if (n) more = 1;
                x->stock_due = (u8)more;
            }
        }
        if ((now + x->slot) % 20 == 3) {
            /* who is who, and the list's line of whoever changed crew */
            sv->n.folk_bytes += (u64)folk_tell(sv->folk, s, &x->folk, x->slot, x->things.owners, x->things.owners_fresh, &x->things.owners_any, folk_send_, &(thing_out){ sv, x });
            if (crew_of(sv, x->slot) != x->crew_told) { x->crew_told = crew_of(sv, x->slot); roster_all(sv, x->slot, 0); }
        }
        if ((now + x->slot) % SIM_HZ == 7 && x->crew_told) mates_to(sv, x);
        if (x->catching || (now + x->slot * 7) % 6 == 0) {
            int more = 0, budget = 6000;
            thing_out o = { sv, x };
            if (x->catching) {
                /* a download: as much as the line carries, and no more waiting in the queue than it sends in a moment */
                host_stats line;
                budget = host_get_stats(sv->h, x->conn, &line) ? 0 : maxi((int)line.chan.cwnd, 64 << 10) - (int)line.chan.queued[PS_BULK];
                if (budget < 8 << 10) budget = 0;
            }
            if (budget) {
                sv->n.thing_bytes += (u64)things_tell(sv->th, s, &x->things, s->players[x->slot].body.pos, budget, thing_send, &o, &more);
                if (!more && (x->catching || !x->settled)) {
                    const u8 done = PM_SETTLED;
                    if (!out(sv, x, PS_BULK, &done, 1, 0)) x->settled = 1; else more = 1;
                }
                x->catching = (u8)more;
            }
        }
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
                            .def = (u16)(d->look % maxi(s->c->creature_count, 1)), .flags = ACT_GROUNDED, .anim = 1, .vital = VITAL_FULL };
            for (int k = 0; k < WEAR_COUNT; k++) a.worn[k] = NONE16;
            x->decoy_prev = d->pos;
            snap_wire_make(&x->decoy, &a, NK_CREATURE);
        }

        vital_update(sv, x, d);
        shots_out(sv, x, now);
        u8 pkt[CHAN_MAX_UNRELIABLE];
        u32 tag = 0;
        const snap_job job = { .s = s, .cache = &sv->cache, .see = &x->see, .who = x->slot, .tick = now, .ack = x->done_seq,
                               .decoy = x->decoy_on ? &x->decoy : 0, .decoy_index = x->decoy_index, .creatures = x->ctop, .vital = x->vital,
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
    /* a body that stood there after its owner left is gone: the place is free, the list loses the line */
    for (int k = 0; k < s->event_count; k++) {
        const u32 slot = s->events[k].who;
        if (s->events[k].kind != EV_PLAYER_GONE || slot >= MAX_PLAYERS || sv->of_player[slot] >= 0 || !sv->body[slot].listed) continue;
        sv->body[slot].listed = 0;
        roster_all(sv, slot, 0);
    }
    things_tick(sv->th, s);
    own_graves_tick(sv->graves, s);
    folk_tick(sv->folk, s);
    sv->cmd_count = 0;
    inputs(sv);
    news(sv);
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
    sv->s = cfg->world ? cfg->world : sim_create(cfg->c, cfg->seed, cfg->map, cfg->gen);
    sim *const s = sv->s;
    /* Dice that nobody can work out from the seed every client is given */
    u64 secret[2];
    sec_random(secret, sizeof secret);
    if (cfg->secret) { secret[0] = cfg->secret; secret[1] = hash_u32((u32)cfg->secret); }
    sim_go_online(s);
    sim_set_secret(s, secret[0]);
    s->rules.pvp = cfg->rules.pvp; s->rules.raze = cfg->rules.raze; s->rules.decay = cfg->rules.decay;
    sv->g = guard_create(secret[1], cfg->guard);
    if (sv->g && cfg->guard_file) guard_load(sv->g, cfg->guard_file);
    sv->th = things_create(s);
    sv->graves = own_graves_create();
    sv->folk = folk_create();
    sec_random(sv->id_key, sizeof sv->id_key);
    if (cfg->host.identity) { const u64 a = sec_hash64(cfg->host.identity->sk, "player ids 1", 12), c = sec_hash64(cfg->host.identity->sk + 16, "player ids 2", 12); memcpy(sv->id_key, &a, 8); memcpy(sv->id_key + 8, &c, 8); }
    bans_load(sv);
    /* The character the world was made with waits for its owner */
    if (cfg->owner) person_key(&s->players[0], cfg->owner);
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
    if (sv->cfg.guard_file) guard_save(sv->g, sv->cfg.guard_file);
    things_destroy(sv->th);
    own_graves_destroy(sv->graves);
    folk_destroy(sv->folk);
    host_destroy(sv->h);
    guard_destroy(sv->g);
    sim_destroy(sv->s);
    free(sv->sess); free(sv->past_player); free(sv->past_creature);
    free(sv);
}
