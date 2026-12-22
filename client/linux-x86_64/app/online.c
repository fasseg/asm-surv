#include "app/online.h"
#include "net/client.h"
#include "net/server.h"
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
    u64 seed; sim *made; server_config scfg;
    double left, server_left;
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
const char *online_text(void) {
    if (!o.cl) return o.hosting ? "Drowning the coast, burning the woods" : "Looking for the server";
    switch (client_state_of(o.cl)) {
    case CL_CONNECTING: return "Knocking";
    case CL_MAKING: return "Drowning the coast, burning the woods";
    default: return "Walking in";
    }
}

static void *make(void *arg) {
    (void)arg;
    if (o.hosting) {
        o.sv = server_create(&o.scfg);
        if (!o.sv) snprintf(o.error, sizeof o.error, "Port %d is taken", o.port);
        else {
            /* the same ground twice: copied, not worked out again */
            terrain *t = malloc(sizeof *t);
            if (t) { memcpy(t, server_sim(o.sv)->ground, sizeof *t); o.made = sim_create_on(&g.c, o.seed, t); }
        }
    } else o.made = sim_create(&g.c, o.seed);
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
    o.cl = client_create(&cfg);
    return o.cl ? 0 : -1;
}

int online_start(const online_options *opt) {
    if (o.on) return -1;
    memset(&o, 0, sizeof o);
    if (sec_init()) { log_msg("no cryptography"); return -1; }
    /* Who we are: a key in the data folder. Without one (--headless) somebody new each time */
    if (opt->key) { if (sec_identity_load(&o.id, opt->key, 1)) { log_msg("the key %s cannot be read or made (it must be readable by its owner only)", opt->key); return -1; } }
    else sec_identity_make(&o.id);
    snprintf(o.name, sizeof o.name, "%s", opt->name && opt->name[0] ? opt->name : "Survivor");
    o.port = opt->port > 0 ? opt->port : PROTO_PORT;
    o.hosting = opt->host;
    o.on = 1;
    if (o.hosting) {
        o.seed = opt->seed;
        snprintf(o.address, sizeof o.address, "127.0.0.1");
        o.scfg = (server_config){ .c = &g.c, .seed = o.seed, .guard = { .watch = 1, .decoys = 1, .kick_proven = 1 }, .owner = o.id.pk };
        host_defaults(&o.scfg.host, 1);
        o.scfg.host.identity = &o.id; o.scfg.host.port = (u16)o.port; o.scfg.host.name = o.name; o.scfg.host.max_conns = 8;
        if (start_job()) { o.on = 0; return -1; }
    } else {
        snprintf(o.address, sizeof o.address, "%s", opt->address);
        if (connect_now()) { log_msg("no network"); o.on = 0; return -1; }
    }
    return 0;
}

void online_leave(void) {
    if (!o.on) return;
    if (atomic_load(&o.job)) { pthread_join(o.thread, 0); atomic_store(&o.job, 0); }
    client_destroy(o.cl);
    if (o.made && o.made != g.s) sim_destroy(o.made);
    server_destroy(o.sv);
    memset(&o, 0, sizeof o);
}

static void fail(const char *why) {
    char text[200];
    snprintf(text, sizeof text, "%s", why);
    online_leave();
    app_leave_world(text);
}

void online_frame(float dt) {
    if (!o.on) return;
    if (atomic_load(&o.job) == 2) {
        pthread_join(o.thread, 0);
        atomic_store(&o.job, 0);
        if (o.error[0] || !o.made) { fail(o.error); return; }
        if (o.hosting && !o.cl && connect_now()) { fail("no network"); return; }
        if (o.cl && client_state_of(o.cl) == CL_MAKING) client_attach(o.cl, o.made);
    }
    if (o.sv && !atomic_load(&o.job)) {
        /* The hosted world keeps its own time, whatever this screen is busy with */
        o.server_left = fmin(o.server_left + (double)dt, 5 * (double)SIM_DT);
        while (o.server_left >= (double)SIM_DT) { o.server_left -= (double)SIM_DT; server_tick(o.sv); }
    }
    if (!o.cl) return;
    const client_state before = client_state_of(o.cl), st = client_update(o.cl);
    if (st == CL_MAKING && !atomic_load(&o.job)) {
        if (o.made) client_attach(o.cl, o.made);
        else { o.seed = client_seed(o.cl); if (start_job()) { fail("cannot start a thread"); return; } }
    }
    if (st == CL_PLAYING && before != CL_PLAYING) { o.left = 0; app_enter_world(o.made, client_me(o.cl)); }
    if (st == CL_ENDED) { const char *text; client_reason(o.cl, &text); fail(text); }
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
    }
    return (float)(o.left / (double)SIM_DT);
}
