#include "app/online.h"
#include "net/client.h"
#include "net/server.h"
#include "ui/online.h"
#include "ui/screens.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

static struct {
    int on, hosting, port;
    client *cl; server *sv;
    sec_identity id;
    char address[128], name[PROTO_NAME], error[160];
    /* the world is made on another thread, as for a game of one's own */
    pthread_t thread; atomic_int job;           /* 0 idle 1 busy 2 done */
    u64 seed; world_map map; int gen; sim *made; server_config scfg;
    double left, server_left;
    char password[PASSWORD_SIZE], server_name[HOST_NAME], save[640], bans[720]; u8 pin[SEC_KEY]; int has_pin, cancelled;
} o;

int online_active(void) { return o.on; }
const char *online_name(u32 who) { return o.cl ? client_name(o.cl, who) : ""; }
const proto_roster *online_player(u32 who) { return o.cl ? client_player(o.cl, who) : 0; }
const proto_info *online_info(void) { return o.cl ? client_info(o.cl) : 0; }
u32 online_me(void) { return o.cl ? client_me(o.cl) : 0; }
int online_say(int kind, const char *text) { return o.cl ? client_say(o.cl, kind, text) : -1; }
int online_chat(proto_chat *out) { return o.cl ? client_chat_next(o.cl, out) : 0; }
int online_admin(const char *line) { return o.cl ? client_admin(o.cl, line) : -1; }
int online_aiming(u32 who) { return o.cl && (client_acts(o.cl, who) & ACT_AIM) != 0; }
u32 online_own_look(const char *key) {
    sec_identity id;
    if (!key || sec_identity_load(&id, key, 1)) return 0;
    const u32 look = sim_look_of(id.pk);
    sec_wipe(&id, sizeof id);
    return look;
}
int online_hosting(void) { return o.on && o.hosting; }
sim *online_world(void) { return o.on && o.sv && g.mode == MODE_GAME ? server_sim(o.sv) : 0; }
online_stage online_stage_now(void) {
    if (o.cancelled) return ONLINE_STOPPING;
    if (!o.cl) return o.hosting ? ONLINE_WORLD : ONLINE_KNOCK;
    switch (client_state_of(o.cl)) {
    case CL_CONNECTING: return ONLINE_KNOCK;
    case CL_MAKING: return o.hosting ? ONLINE_ENTER : ONLINE_WORLD;
    default: return ONLINE_ENTER;
    }
}

static void *make(void *arg) {
    (void)arg;
    if (o.hosting) {
        if (o.save[0]) {
            double time;
            if (save_peek(o.save, &o.seed, &o.map, &o.gen, &time) || !(o.scfg.world = sim_create(&g.c, o.seed, o.map, o.gen)) || sim_load(o.scfg.world, o.save, o.error, sizeof o.error)) {
                if (!o.error[0]) snprintf(o.error, sizeof o.error, "The save can't be read");
                if (o.scfg.world) sim_destroy(o.scfg.world);
                atomic_store(&o.job, 2);
                return 0;
            }
        }
        o.sv = server_create(&o.scfg);
        if (!o.sv && o.scfg.world) sim_destroy(o.scfg.world);
        if (!o.sv) snprintf(o.error, sizeof o.error, "UDP port %d is already in use, perhaps by another server on this computer. Choose another port.", o.port);
        else {
            /* the same ground twice: copied, not worked out again */
            terrain *t = malloc(sizeof *t);
            if (t) { memcpy(t, server_sim(o.sv)->ground, sizeof *t); o.made = sim_create_on(&g.c, o.seed, t); }
        }
    } else o.made = sim_create(&g.c, o.seed, o.map, o.gen);
    if (!o.made && !o.error[0]) snprintf(o.error, sizeof o.error, "Not enough memory");
    atomic_store(&o.job, 2);
    return 0;
}
static int start_job(void) {
    o.made = 0;
    atomic_store(&o.job, 1);
    if (pthread_create(&o.thread, 0, make, 0)) { atomic_store(&o.job, 0); return -1; }
    return 0;
}

static int connect_now(void) {
    client_config cfg = { .c = &g.c, .address = o.address, .port = (u16)o.port, .name = o.name };
    host_defaults(&cfg.host, 0);
    cfg.host.identity = &o.id;
    cfg.password = o.password;
    cfg.pinned = o.hosting ? o.id.pk : o.has_pin ? o.pin : 0;
    o.cl = client_create(&cfg);
    sec_wipe(o.password, sizeof o.password);                 /* nobody needs it any more */
    return o.cl ? 0 : -1;
}

/* Not even begun: the screens say why */
static int refuse(const char *why) {
    log_msg("%s", why);
    online_ended(FAIL_LOCAL, 0, why);
    return -1;
}

static void ask_server(int argc, const char **argv);
int online_start(const online_options *opt) {
    char text[700];
    if (o.on) return -1;
    memset(&o, 0, sizeof o);
    if (sec_init()) return refuse("No cryptography: libsodium doesn't work on this computer.");
    /* Who we are: a key in the data folder. Without one (--headless) somebody new each time */
    if (opt->key) { if (sec_identity_load(&o.id, opt->key, 1)) { snprintf(text, sizeof text, "Your key %s can't be read or made. Nobody but you may have the right to read that file.", opt->key); return refuse(text); } }
    else sec_identity_make(&o.id);
    snprintf(o.name, sizeof o.name, "%s", opt->name && opt->name[0] ? opt->name : "Survivor");
    /* what a server's owner needs to make this player an admin. Public: it proves nothing to whoever reads it */
    char hex[2 * SEC_KEY + 1];
    for (int i = 0; i < SEC_KEY; i++) snprintf(hex + 2 * i, 3, "%02x", o.id.pk[i]);
    log_msg("this game's key: %s", hex);
    o.port = opt->port > 0 ? opt->port : PROTO_PORT;
    o.hosting = opt->host;
    snprintf(o.password, sizeof o.password, "%s", opt->password ? opt->password : "");
    snprintf(o.save, sizeof o.save, "%s", opt->save ? opt->save : "");
    snprintf(o.server_name, sizeof o.server_name, "%s", opt->server_name && opt->server_name[0] ? opt->server_name : o.name);
    if (opt->pinned) { memcpy(o.pin, opt->pinned, SEC_KEY); o.has_pin = 1; }
    o.on = 1;
    if (o.hosting) {
        o.seed = opt->seed; o.map = opt->map; o.gen = WORLD_GEN;
        snprintf(o.address, sizeof o.address, "127.0.0.1");
        o.scfg = (server_config){ .c = &g.c, .seed = o.seed, .map = o.map, .gen = o.gen, .guard = { .watch = 1, .decoys = 1, .kick_proven = 1 }, .owner = o.id.pk, .rules = { .pvp = opt->pvp != 0, .raze = opt->raze != 0 } };
        host_defaults(&o.scfg.host, 1);
        o.scfg.host.identity = &o.id; o.scfg.host.port = (u16)o.port; o.scfg.host.name = o.server_name; o.scfg.host.max_conns = (u16)(opt->slots ? clampi(opt->slots, 2, MAX_PLAYERS) : 8);
        o.scfg.host.password = o.password[0] ? o.password : 0;
        /* whom this player has banned stays banned in whatever they host next: the list lies beside their key */
        if (opt->key && snprintf(o.bans, sizeof o.bans, "%s.bans", opt->key) < (int)sizeof o.bans) o.scfg.ban_file = o.bans;
        o.scfg.newcomers = 8;                       /* strangers a day from one address, as on a dedicated server */
        if (start_job()) { o.on = 0; return refuse("The computer has no thread to spare."); }
    } else {
        snprintf(o.address, sizeof o.address, "%s", opt->address);
        online_going(o.address);
        if (connect_now()) { o.on = 0; return refuse("There is no network on this computer."); }
    }
    console_cheats_elsewhere(ask_server);
    return 0;
}

/* A cheat typed into the console of a world that is the server's: the server decides and does it */
static void ask_server(int argc, const char **argv) {
    char line[PROTO_CHAT] = "";
    size_t n = 0;
    for (int i = 0; i < argc; i++) {
        const int quote = !argv[i][0] || strchr(argv[i], ' ') != 0;
        const int k = snprintf(line + n, sizeof line - n, quote ? "%s\"%s\"" : "%s%s", i ? " " : "", argv[i]);
        if (k < 0 || (size_t)k >= sizeof line - n) { console_print("too long"); return; }
        n += (size_t)k;
    }
    if (!o.cl || client_state_of(o.cl) != CL_PLAYING || client_admin(o.cl, line)) console_print("not in the world yet");
}

void online_leave(void) {
    console_cheats_elsewhere(0);
    if (!o.on) return;
    if (atomic_load(&o.job)) { pthread_join(o.thread, 0); atomic_store(&o.job, 0); }
    client_destroy(o.cl);
    if (o.made && o.made != g.s) sim_destroy(o.made);
    server_destroy(o.sv);
    memset(&o, 0, sizeof o);
}

static void fail(int reason, const char *why) {
    char text[200];
    const int playing = g.mode == MODE_GAME;
    snprintf(text, sizeof text, "%s", why);
    if (text[0]) log_msg("%s", text);
    online_leave();
    app_leave_world();
    online_ended(reason, playing, text);
}
void online_cancel(void) {
    if (!o.on || g.mode == MODE_GAME) return;
    if (atomic_load(&o.job) != 1) { fail(NET_OK, ""); return; }
    o.cancelled = 1;                            /* a world in the making can't be stopped, but the server need not wait */
    client_destroy(o.cl);
    o.cl = 0;
}

void online_frame(float dt) {
    if (!o.on) return;
    if (atomic_load(&o.job) == 2) {
        if (o.cancelled) { fail(NET_OK, ""); return; }
        pthread_join(o.thread, 0);
        atomic_store(&o.job, 0);
        if (o.error[0] || !o.made) { fail(FAIL_LOCAL, o.error); return; }
        if (o.hosting && !o.cl && connect_now()) { fail(FAIL_LOCAL, "There is no network on this computer."); return; }
        if (o.cl && client_state_of(o.cl) == CL_MAKING) client_attach(o.cl, o.made);
    }
    if (o.sv && !atomic_load(&o.job)) {
        /* The hosted world keeps its own time, whatever this screen is busy with */
        o.server_left = fmin(o.server_left + (double)dt, 5 * (double)SIM_DT);
        while (o.server_left >= (double)SIM_DT) { o.server_left -= (double)SIM_DT; server_tick(o.sv); }
    }
    if (!o.cl) return;
    proto_chat word;
    while (client_word_next(o.cl, &word)) console_print("server: %s", word.text);
    /* a case of the guard, for admins: numbers and fixed words. The console shows its start, the log all of it */
    for (static char json[PROTO_CASE]; client_case_next(o.cl, json);) { console_print("case: %.160s", json); log_msg("guard case: %s", json); }
    const client_state before = client_state_of(o.cl), st = client_update(o.cl);
    if (st == CL_MAKING && !atomic_load(&o.job)) {
        if (o.made) client_attach(o.cl, o.made);
        else { o.seed = client_seed(o.cl); o.map = client_map(o.cl); o.gen = client_gen(o.cl); if (start_job()) { fail(FAIL_LOCAL, "The computer has no thread to spare."); return; } }
    }
    if (st == CL_PLAYING && before != CL_PLAYING) { o.left = 0; app_enter_world(o.made, client_me(o.cl)); online_joined(host_key(client_host(o.cl), client_conn(o.cl))); }
    if (st == CL_ENDED) { const char *text; const int reason = client_reason(o.cl, &text); fail(reason, text); }
}

float online_ticks(sim_input *held, float dt) {
    sim *const s = g.s;
    if (!o.cl || !s || client_state_of(o.cl) != CL_PLAYING) return 1;
    o.left = fmin(o.left + (double)dt, 0.25);       /* after a hitch the body stands for a moment; the world went on without us */
    held->yaw = g.yaw;
    held->pitch = g.pitch;
    while (o.left >= (double)SIM_DT) {
        o.left -= (double)SIM_DT;
        scene_before_tick(s);
        client_tick(o.cl, held, g.cmds, g.cmd_count);
        g.cmd_count = 0;
        for (int i = 0; i < s->event_count; i++) hud_event(s, &s->events[i]);
        scene_after_tick(s);
        app_follow_opened();
    }
    return (float)(o.left / (double)SIM_DT);
}

/* --- what the screens show and what they ask for ---
 * Crew names come from the copy of the world (PM_FOLK fills its crews), the rest from the list, the card and what
 * the server tells its admins. On a server of others an admin's kick and ban go as console lines. */

static u16 ping_of(host *h, host_conn c) {
    host_stats st;
    return h && c && !host_get_stats(h, c, &st) ? (u16)clampf(st.chan.rtt_ms + 0.5f, 1, 9999) : 0;
}
void online_feed_frame(void) {
    online_feed *const f = &online_now;
    const u32 mine = online_me();
    memset(f, 0, sizeof *f);
    if (!o.cl || g.mode != MODE_GAME) return;
    const proto_info *const card = online_info();
    f->on = f->can_chat = 1;
    f->hosting = o.hosting;
    f->can_kick = f->can_ban = o.hosting || card->role == ROLE_ADMIN;
    f->stay = card->stay; f->stay_fight = card->stay_fight;
    text_clean(f->server, sizeof f->server, card->name);
    text_clean(f->note, sizeof f->note, card->note);
    f->slots = card->slots;
    f->left_count = client_left(o.cl, f->left, COUNT(f->left));
    {
        own_pipes w;
        client_pipes(o.cl, 0, &w);
        f->pipes.dev = w.dev; f->pipes.made = (float)w.made * 0.1f; f->pipes.used = (float)w.used * 0.1f; f->pipes.stored = (float)w.stored; f->pipes.capacity = (float)w.capacity; f->pipes.dirty = (int)w.dirty;
    }
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        const proto_roster *const r = online_player(i);
        online_person *const p = &f->people[i];
        if (!r) continue;
        p->here = 1; p->admin = r->role == ROLE_ADMIN; p->crew = r->crew; p->id = r->id;
        if (r->crew && r->crew <= MAX_CREWS && g.s && g.s->crews[r->crew - 1].used) text_clean(p->crew_name, sizeof p->crew_name, g.s->crews[r->crew - 1].name);
        p->pos_known = (u8)client_mate(o.cl, i, &p->pos);
        p->ping_ms = r->ping_ms;
        text_clean(p->name, sizeof p->name, r->name);
        if (!p->name[0]) snprintf(p->name, sizeof p->name, "Player %u", i + 1);   /* a name of nothing the font has */
    }
    f->people[mine].here = 1;
    f->people[mine].ping_ms = ping_of(client_host(o.cl), client_conn(o.cl));      /* ours is fresher than the list's */
    {
        static u64 ids[ONLINE_BANS];
        static char names[ONLINE_BANS][PROTO_NAME];
        f->ban_count = !f->can_ban ? 0 : o.sv ? server_bans(o.sv, ids, names, ONLINE_BANS) : client_bans(o.cl, ids, names, ONLINE_BANS);
        for (int i = 0; i < f->ban_count; i++) { f->bans[i].id = ids[i]; text_clean(f->bans[i].name, sizeof f->bans[i].name, names[i]); }
    }
    const u32 hush = client_hushed(o.cl);
    if (hush) online_hushed((float)hush / 10);
    for (proto_chat m; online_chat(&m);) online_heard(m.kind == CHAT_CREW ? TALK_CREW : m.kind == CHAT_SERVER ? TALK_NEWS : TALK_ALL, m.kind == CHAT_SERVER ? NOBODY : m.from, m.text);
}
int online_kick(u32 who, const char *why) {
    char line[PROTO_CHAT];
    if (!o.cl || who >= MAX_PLAYERS || who == client_me(o.cl)) return -1;
    if (o.sv) return server_kick(o.sv, who, why);
    snprintf(line, sizeof line, "kick %u %s", who, why ? why : "");
    return client_admin(o.cl, line);
}
int online_ban_player(u32 who) {
    char line[32];
    if (!o.cl || who >= MAX_PLAYERS || who == client_me(o.cl)) return -1;
    if (o.sv) return server_ban(o.sv, who);
    snprintf(line, sizeof line, "ban %u", who);
    return client_admin(o.cl, line);
}
int online_unban(u64 id) {
    char line[40];
    if (!o.cl) return -1;
    if (o.sv) return server_unban(o.sv, id);
    snprintf(line, sizeof line, "unban %016llx", (unsigned long long)id);
    return client_admin(o.cl, line);
}
