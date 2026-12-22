/* Who may take up memory or time here, and how much:
 *  - a packet from an address that has not answered a cookie: nothing kept, a short answer at most (secure.c);
 *  - an address that has: a few pending handshakes, at a limited rate, in a table of fixed size;
 *  - a connection: its channel's fixed windows, and a limited number of packets per second.
 * Everything a packet says about lengths and numbers is checked by the layer that reads it. */
#include "net/host.h"
#include "net/bits.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum {
    SLOT_BITS = 12, MAX_SLOTS = 1 << SLOT_BITS,        /* a connection's number is its slot and 20 random bits */
    PENDING_LIFE = 10000000, REFUSED_LIFE = 5000000, PENDING_OLD = 3000000, PENDING_PER_HOST = 8,
    CONNECT_TIME = 10000000, RESEND_FIRST = 250000, RESEND_MAX = 2000000, WORK_TIME = 50,
    ADDR_TABLE = 4096, BLOCK = 64 << 10, PER_UPDATE = 16384, PER_FLUSH = 64,
    PROBE_EVERY = 250000, ASKED = 8, ASK_LIFE = 5000000, FOUND = 32,
    Q_MAGIC = 1, Q_NONCE = 5,
    I_NONCE = 1, I_VERSION = 9, I_APP = 11, I_PLAYERS = 43, I_SLOTS = 45, I_FLAGS = 47, I_NAME_LEN = 48, I_NAME = 49, I_KEY = 97, I_SIG = 129,
};
static_assert(I_SIG + SEC_SIGNATURE == HOST_INFO_SIZE && I_NAME + HOST_NAME == I_KEY, "layout of the server's answer");
static_assert(HOST_INFO_SIZE <= HOST_QUERY_SIZE, "an answer may not be larger than the question");
#define INFO_LABEL "asm-surv/1 server info"
static const u8 query_magic[4] = { 'A', 'S', 'R', 'V' };

enum { SLOT_FREE, SLOT_PENDING, SLOT_REFUSED, SLOT_LIVE, SLOT_OUT, SLOT_DEAD };
enum { OUT_LOOKUP, OUT_HELLO, OUT_JOB, OUT_WAIT, OUT_FINISH, OUT_OPEN };
enum { JOB_RUN, JOB_DONE, JOB_LEFT };
enum { JOB_WORK, JOB_PASSWORD };

typedef struct bucket { float tokens; i64 time; } bucket;
typedef struct addr_slot { u64 key; bucket b; } addr_slot;

/* Slow things a joining client has to do, off the thread that draws the game */
typedef struct job {
    _Atomic int state;
    int kind, ok, bits;
    char password[128];
    u8 salt[SEC_SALT], key[32], cookie[SEC_COOKIE], pk[SEC_KEY];
    u64 nonce;
} job;

typedef struct outgoing {
    sec_client cl;
    net_lookup *lookup;
    net_addr addrs[4];
    int addr_count, state, index;
    u8 locked, has_pin, tried_work;
    u8 pinned[SEC_KEY], finish[SEC_FINISH_SIZE];
    char password[128];
    job *job;
    i64 next_send, resend, deadline, give_up;
} outgoing;

typedef struct conn {
    host *h;
    host_conn id;
    u32 wire_id;                   /* what the other side writes into its packets to us */
    u8 state, role, has_key;
    u8 key[SEC_KEY];
    net_addr addr;
    i64 since;
    chan *ch;
    bucket rate, moves;
    u64 refused, moved;
    i64 win_time; u64 win[4]; float per_s[4];
    /* an address the connection may be moving to, not yet proved */
    net_addr cand; u64 cand_token; i64 probe_next; u8 cand_active;
    sec_pending *pend;             /* handshake under way (server side) */
    u8 refusal[SEC_FINISH_SIZE]; int refusal_len;
    outgoing *out;                      /* a connection we started */
} conn;

typedef struct queued { host_event e; u8 *heap; } queued;
typedef struct block { struct block *next; u32 used, cap; u8 data[]; } block;

struct host {
    host_config cfg;
    net_socket *sock;
    sec_identity id;
    sec_server sv;
    char name[HOST_NAME];
    u8 inline_jobs;
    i64 now;
    conn *slots; u32 slot_count, cursor, pending_max;
    u32 live_count, pending_count, out_count;
    bucket accepts;
    const net_addr *cur_from;
    /* read by the socket's thread */
    _Atomic u32 *live;             /* numbers that packets may carry, by slot */
    _Atomic u32 out_ids[HOST_OUT];
    _Atomic u32 replies_wanted, players;
    _Atomic u64 n_limited, n_unknown, n_queries;
    /* the socket's thread only */
    addr_slot *addrs; u8 addr_key[16]; bucket infos;
    /* events */
    queued *q; u32 q_count, q_read, q_cap;
    block *blocks;
    /* looking for servers */
    struct { u8 nonce[8]; i64 time; u8 used, broadcast; } asked[ASKED]; u32 asked_next;
    u8 found[FOUND][SEC_KEY]; u32 found_count;
    host_totals n;
};

static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static u32 get16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }

static int bucket_take(bucket *b, i64 now, float rate, float burst) {
    if (rate <= 0) return 1;                             /* no limit set */
    if (now > b->time) {
        b->tokens += (float)((double)(now - b->time) * 1e-6) * rate;
        if (b->tokens > burst) b->tokens = burst;
        b->time = now;
    }
    if (b->tokens < 1) return 0;
    b->tokens -= 1;
    return 1;
}

/* Text from outside or from a config file: valid and without control characters, or empty */
static void clean(char *out, size_t cap, const char *text, size_t n) {
    u8 scratch[HOST_NAME + 16];
    bitio b = bits_writer(scratch, sizeof scratch);
    if (n >= cap) n = cap - 1;
    if (n) memcpy(out, text, n);
    out[n] = 0;
    if (strlen(out) != n) { out[0] = 0; return; }
    bits_string(&b, out, cap);
    if (b.bad) out[0] = 0;
}

void host_defaults(host_config *c, int server) {
    *c = (host_config){ .listen = server != 0, .max_conns = server ? 128 : 0, .stranger_rate = 20, .stranger_burst = 60, .accept_rate = 200 };
    chan_defaults(&c->chan);
    if (server) {
        /* A client's packets are its inputs and its acknowledgements, one for every four packets of ours. The cap on what we
         * send it in large messages keeps those well below the limit on what we take from it. */
        c->conn_rate = 1000; c->conn_burst = 2000;
        c->chan.max_rate = 4 << 20;
    } else c->chan.max_message[3] = CHAN_MAX_MESSAGE;    /* the world comes down this stream; a server takes nothing that large */
}

/* --- events --- */

static void *keep(host *h, const void *src, u32 n) {
    block *b = h->blocks;
    if (!b || b->cap - b->used < n) {
        const u32 cap = n > BLOCK ? n : BLOCK;
        b = malloc(sizeof *b + cap);
        if (!b) die("out of memory for network events");
        *b = (block){ .next = h->blocks, .cap = cap };
        h->blocks = b;
    }
    u8 *const at = b->data + b->used;
    if (n) memcpy(at, src, n);
    b->used += n;
    return at;
}

static queued *push(host *h, host_event_type type, const conn *c) {
    if (h->q_count == h->q_cap) {
        h->q_cap = h->q_cap ? h->q_cap * 2 : 256;
        h->q = realloc(h->q, h->q_cap * sizeof *h->q);
        if (!h->q) die("out of memory for network events");
    }
    queued *const e = &h->q[h->q_count++];
    *e = (queued){ .e = { .type = type, .conn = c ? c->id : 0 } };
    return e;
}

int host_next(host *h, host_event *e) {
    if (h->q_read == h->q_count) return 0;
    *e = h->q[h->q_read++].e;
    return 1;
}

u8 *host_take(host *h, const host_event *e) {
    for (u32 i = 0; i < h->q_read; i++) if (h->q[i].heap && h->q[i].heap == e->data) { h->q[i].heap = 0; return (u8 *)e->data; }
    return 0;
}

/* --- slots --- */

static conn *by_id(const host *h, host_conn id) {
    conn *const c = (id & (MAX_SLOTS - 1)) < h->slot_count ? &h->slots[id & (MAX_SLOTS - 1)] : 0;
    return c && id && c->id == id && c->state != SLOT_FREE ? c : 0;
}
static conn *by_wire(const host *h, u32 id) {
    conn *const c = by_id(h, id);
    if (c && c->state != SLOT_OUT && c->wire_id == id) return c;
    for (u32 i = 0; h->out_count && i < h->slot_count; i++) if (h->slots[i].state == SLOT_OUT && h->slots[i].wire_id == id) return &h->slots[i];
    return 0;
}
static int usable(const conn *c) { return c && c->ch && (c->state == SLOT_LIVE || (c->state == SLOT_OUT && c->out->state == OUT_OPEN)) && chan_state(c->ch) == CHAN_OPEN; }

static conn *slot_new(host *h, int state) {
    for (u32 k = 0; k < h->slot_count; k++) {
        const u32 i = (h->cursor + k) % h->slot_count;
        conn *const c = &h->slots[i];
        if (c->state != SLOT_FREE) continue;
        u32 gen;
        do { sec_random(&gen, sizeof gen); gen &= 0xfffff; } while (!gen);
        *c = (conn){ .h = h, .state = (u8)state, .id = gen << SLOT_BITS | i, .since = h->now, .win_time = h->now };
        c->wire_id = c->id;
        h->cursor = i + 1;
        return c;
    }
    return 0;
}

static void job_leave(job *j) {
    int expect = JOB_RUN;
    if (!atomic_compare_exchange_strong(&j->state, &expect, JOB_LEFT)) { sec_wipe(j, sizeof *j); free(j); }   /* else its thread frees it */
}

static void slot_free(host *h, conn *c) {
    chan_destroy(c->ch);
    if (c->pend) { sec_wipe(c->pend, sizeof *c->pend); free(c->pend); }
    if (c->out) {
        net_lookup_free(c->out->lookup);
        if (c->out->job) job_leave(c->out->job);
        sec_wipe(c->out, sizeof *c->out);
        free(c->out);
    }
    (void)h;
    *c = (conn){ 0 };
}

/* The connection is over: tell the game. The slot stays readable until the events have been read. */
static void drop(host *h, conn *c, int reason, const char *text, int by_peer) {
    queued *const e = push(h, HOST_DISCONNECTED, c);
    e->e.reason = reason; e->e.by_peer = by_peer;
    e->e.text = keep(h, text ? text : "", (u32)strlen(text ? text : "") + 1);
    if (c->state == SLOT_LIVE) {
        atomic_store(&h->live[c->id & (MAX_SLOTS - 1)], 0);
        atomic_store(&h->players, --h->live_count);
    } else if (c->state == SLOT_OUT) {
        atomic_store(&h->out_ids[c->out->index], 0);
        h->out_count--;
    }
    c->state = SLOT_DEAD;
}

static void forget_pending(host *h, conn *c) {
    atomic_store(&h->live[c->id & (MAX_SLOTS - 1)], 0);
    h->pending_count--;
    slot_free(h, c);
}

/* --- what the channel reports --- */

static int on_message(void *ctx, int stream, u8 *data, u32 len, int heap) {
    conn *const c = ctx;
    queued *const e = push(c->h, HOST_MESSAGE, c);
    e->e.stream = stream; e->e.len = len;
    if (heap) { e->heap = data; e->e.data = data; return 1; }
    e->e.data = keep(c->h, data, len);
    return 0;
}
static void on_verdict(void *ctx, u32 tag, int delivered) {
    conn *const c = ctx;
    push(c->h, delivered ? HOST_DELIVERED : HOST_LOST, c)->e.tag = tag;
}
static void on_progress(void *ctx, int stream, u32 have, u32 total) {
    conn *const c = ctx;
    queued *const e = push(c->h, HOST_PROGRESS, c);
    e->e.stream = stream; e->e.have = have; e->e.total = total;
}
/* The answer to our "are you really there?" came, from the address we asked: only now do we send there */
static void on_path(void *ctx, int response, u64 token) {
    conn *const c = ctx;
    host *const h = c->h;
    if (!response || !c->cand_active || token != c->cand_token || !h->cur_from || !net_addr_same(h->cur_from, &c->cand)) return;
    c->addr = c->cand;
    c->cand_active = 0; c->moved++;
    chan_path_changed(c->ch);
}

static chan *make_chan(host *h, conn *c, const sec_session *s) {
    chan_config cfg = h->cfg.chan;
    cfg.hooks = (chan_hooks){ c, on_message, on_verdict, on_progress, on_path };
    chan *const ch = chan_create(&cfg, s, h->now);
    if (!ch) die("out of memory for a connection");
    return ch;
}

/* --- first look at every packet. On a server this runs on the socket's thread --- */

static int stranger_ok(host *h, i64 now, const net_addr *from) {
    u8 who[8];
    const u64 key = sec_hash64(h->addr_key, who, (size_t)net_addr_host(from, who)) | 1;
    addr_slot *const a = &h->addrs[key >> 40 & (ADDR_TABLE - 1)];
    if (a->key != key) *a = (addr_slot){ key, { h->cfg.stranger_burst, now } };    /* two addresses in one place: the newer one starts afresh */
    if (bucket_take(&a->b, now, h->cfg.stranger_rate, h->cfg.stranger_burst)) return 1;
    atomic_fetch_add_explicit(&h->n_limited, 1, memory_order_relaxed);
    return 0;
}

static int known_id(host *h, u32 id) {
    if (!id) return 0;
    if (atomic_load_explicit(&h->live[id & (MAX_SLOTS - 1)], memory_order_relaxed) == id) return 1;
    for (int i = 0; i < HOST_OUT; i++) if (atomic_load_explicit(&h->out_ids[i], memory_order_relaxed) == id) return 1;
    atomic_fetch_add_explicit(&h->n_unknown, 1, memory_order_relaxed);
    return 0;
}

static int info_make(host *h, const u8 *query, u8 *out) {
    const size_t n = strlen(h->name);
    memset(out, 0, HOST_INFO_SIZE);
    out[0] = SEC_PKT_INFO;
    memcpy(out + I_NONCE, query + Q_NONCE, 8);
    put16(out + I_VERSION, SEC_VERSION);
    memcpy(out + I_APP, h->cfg.app_hash, SEC_APP_HASH);
    put16(out + I_PLAYERS, atomic_load_explicit(&h->players, memory_order_relaxed));
    put16(out + I_SLOTS, h->cfg.max_conns);
    out[I_FLAGS] = h->sv.has_password;
    out[I_NAME_LEN] = (u8)n;
    memcpy(out + I_NAME, h->name, n);
    memcpy(out + I_KEY, h->id.pk, SEC_KEY);
    sec_sign(&h->id, INFO_LABEL, out, I_SIG, out + I_SIG);
    return HOST_INFO_SIZE;
}

static int filter(void *ctx, i64 now, const net_addr *from, const u8 *pkt, int len, u8 *reply) {
    host *const h = ctx;
    u8 who[18];
    if (len < 1) return NET_DROP;
    switch (pkt[0] & 15) {
    case SEC_PKT_DATA: return len >= SEC_OVERHEAD && known_id(h, sec_packet_id(pkt)) ? NET_PASS : NET_DROP;
    case SEC_PKT_FINISH: return len == SEC_FINISH_SIZE && known_id(h, get32(pkt + 1)) && stranger_ok(h, now, from) ? NET_PASS : NET_DROP;
    case SEC_PKT_HELLO: {
        if (len != SEC_HELLO_SIZE || !stranger_ok(h, now, from)) return NET_DROP;
        memcpy(who, from->ip, 16); who[16] = (u8)from->port; who[17] = (u8)(from->port >> 8);
        return sec_server_filter(&h->sv, who, sizeof who, (u32)(now / 1000000), pkt, len, reply);   /* 0 lets it pass */
    }
    case SEC_PKT_QUERY:
        if (len != HOST_QUERY_SIZE || memcmp(pkt + Q_MAGIC, query_magic, 4) || !stranger_ok(h, now, from) || !bucket_take(&h->infos, now, 200, 200)) return NET_DROP;
        atomic_fetch_add_explicit(&h->n_queries, 1, memory_order_relaxed);
        return info_make(h, pkt, reply);
    case SEC_PKT_COOKIE: case SEC_PKT_REFUSE: case SEC_PKT_ACCEPT: case SEC_PKT_INFO:
        return len <= HOST_QUERY_SIZE && atomic_load_explicit(&h->replies_wanted, memory_order_relaxed) ? NET_PASS : NET_DROP;
    default: return NET_DROP;
    }
}

/* --- server: strangers become connections --- */

static void on_hello(host *h, const net_addr *from, const u8 *pkt, int len) {
    u8 reply[SEC_REFUSE_SIZE], mine[8], theirs[8];
    conn *oldest = 0;
    u32 same_host = 0;
    const int mine_len = net_addr_host(from, mine);
    for (u32 i = 0; i < h->slot_count; i++) {
        conn *const c = &h->slots[i];
        if (c->state != SLOT_PENDING && c->state != SLOT_REFUSED) continue;
        if (c->state == SLOT_PENDING && net_addr_same(&c->addr, from) && !memcmp(c->pend->hello_id, sec_hello_id(pkt), 8)) {
            net_send(h->sock, from, c->pend->reply, SEC_ACCEPT_SIZE);   /* our answer got lost: the same again */
            return;
        }
        if (net_addr_host(&c->addr, theirs) == mine_len && !memcmp(mine, theirs, (size_t)mine_len)) same_host++;
        if (!oldest || c->since < oldest->since) oldest = c;
    }
    if (h->live_count >= (u32)h->cfg.max_conns + h->cfg.reserved) { h->n.refused++; net_send(h->sock, from, reply, sec_server_refuse(pkt, NET_FULL, reply)); return; }
    if (same_host >= PENDING_PER_HOST || !bucket_take(&h->accepts, h->now, h->cfg.accept_rate, h->cfg.accept_rate)) { h->n.busy++; net_send(h->sock, from, reply, sec_server_refuse(pkt, NET_BUSY, reply)); return; }
    if (h->pending_count >= h->pending_max) {
        /* Full of half-made connections: one that has had its time makes room, otherwise the newcomer waits */
        if (!oldest || h->now - oldest->since < PENDING_OLD) { h->n.busy++; net_send(h->sock, from, reply, sec_server_refuse(pkt, NET_BUSY, reply)); return; }
        forget_pending(h, oldest);
    }
    conn *const c = slot_new(h, SLOT_PENDING);
    if (!c) { h->n.busy++; net_send(h->sock, from, reply, sec_server_refuse(pkt, NET_BUSY, reply)); return; }
    c->addr = *from;
    c->pend = malloc(sizeof *c->pend);
    if (!c->pend || sec_server_accept(&h->sv, c->pend, pkt, len, c->id)) { free(c->pend); *c = (conn){ 0 }; return; }
    h->pending_count++; h->n.accepted++;
    atomic_store(&h->live[c->id & (MAX_SLOTS - 1)], c->id);
    net_send(h->sock, from, c->pend->reply, SEC_ACCEPT_SIZE);
}

static void on_finish(host *h, const net_addr *from, const u8 *pkt, int len) {
    conn *const c = by_id(h, get32(pkt + 1));
    sec_session s;
    sec_joined who;
    if (!c || !net_addr_same(&c->addr, from)) return;
    if (c->state == SLOT_REFUSED) { net_send(h->sock, from, c->refusal, c->refusal_len); return; }   /* the no got lost */
    if (c->state != SLOT_PENDING) return;
    if (sec_server_finish(&h->sv, c->pend, pkt, len, &s, &who)) { h->n.bad_finish++; return; }
    int reason = NET_OK, known = 0;
    u8 role = 0;
    if (!who.password_ok) reason = NET_PASSWORD;
    else if (h->cfg.admit) reason = h->cfg.admit(h->cfg.admit_ctx, who.key, from, &known, &role);
    if (!reason && !who.work_ok && !known) reason = NET_WORK;
    if (!reason && h->live_count >= (u32)h->cfg.max_conns + (role ? h->cfg.reserved : 0)) reason = NET_FULL;
    sec_wipe(c->pend, sizeof *c->pend); free(c->pend); c->pend = 0;
    if (reason) {
        /* A no that only the real client can read, and that nobody else could have sent */
        c->refusal_len = chan_close_packet(&s, reason < 0 || reason >= NET_REASONS ? NET_CLOSED : reason, "", c->refusal);
        c->state = SLOT_REFUSED; c->since = h->now - (PENDING_LIFE - REFUSED_LIFE);
        h->n.refused++;
        net_send(h->sock, from, c->refusal, c->refusal_len);
        sec_wipe(&s, sizeof s);
        return;
    }
    /* One key, one connection: the newer one is the one that is still there */
    for (u32 i = 0; i < h->slot_count; i++) {
        conn *const old = &h->slots[i];
        if (old->state == SLOT_LIVE && !memcmp(old->key, who.key, SEC_KEY)) chan_close(old->ch, h->now, NET_CLOSED, "connected again from elsewhere");
    }
    memcpy(c->key, who.key, SEC_KEY);
    c->has_key = 1; c->role = role;
    c->state = SLOT_LIVE; c->since = c->win_time = h->now;
    c->ch = make_chan(h, c, &s);
    sec_wipe(&s, sizeof s);
    h->pending_count--; h->n.joined++;
    atomic_store(&h->players, ++h->live_count);
    push(h, HOST_CONNECTED, c);
}

/* --- client: joining --- */

static void *job_main(void *arg) {
    job *const j = arg;
    if (j->kind == JOB_PASSWORD) j->ok = !sec_password_key(j->key, j->password, j->salt);
    else {
        /* The cookie the work is bound to runs out after a minute: no point in going on for longer */
        const time_t until = time(0) + WORK_TIME;
        while (!j->ok && atomic_load(&j->state) == JOB_RUN && time(0) < until) j->ok = sec_work_solve(j->cookie, j->pk, j->bits, 1 << 14, &j->nonce);
    }
    int expect = JOB_RUN;
    if (!atomic_compare_exchange_strong(&j->state, &expect, JOB_DONE)) { sec_wipe(j, sizeof *j); free(j); }
    return 0;
}

static void job_start(host *h, conn *c, int kind) {
    outgoing *const o = c->out;
    job *const j = calloc(1, sizeof *j);
    pthread_t thread;
    pthread_attr_t attr;
    if (!j) die("out of memory");
    j->kind = kind; j->bits = o->cl.work_bits;
    memcpy(j->password, o->password, sizeof j->password);
    memcpy(j->salt, o->cl.pw_salt, SEC_SALT); memcpy(j->cookie, o->cl.cookie, SEC_COOKIE); memcpy(j->pk, h->id.pk, SEC_KEY);
    o->job = j; o->state = OUT_JOB;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (h->inline_jobs || pthread_create(&thread, &attr, job_main, j)) job_main(j);   /* in a simulated world everything happens in order */
    pthread_attr_destroy(&attr);
}

static void send_hello(host *h, conn *c) {
    u8 pkt[SEC_HELLO_SIZE];
    outgoing *const o = c->out;
    sec_client_hello(&o->cl, pkt);
    if (o->locked) net_send(h->sock, &c->addr, pkt, sizeof pkt);
    else for (int i = 0; i < o->addr_count; i++) net_send(h->sock, &o->addrs[i], pkt, sizeof pkt);   /* whichever family answers first */
    o->next_send = h->now + o->resend;
    o->resend = o->resend * 3 / 2 > RESEND_MAX ? RESEND_MAX : o->resend * 3 / 2;
}

static void attempt(host *h, conn *c, int do_work) {
    outgoing *const o = c->out;
    do sec_client_start(&o->cl, &h->id, h->cfg.app_hash, o->has_pin ? o->pinned : 0, do_work); while (!sec_client_id(&o->cl));
    c->wire_id = sec_client_id(&o->cl);
    atomic_store(&h->out_ids[o->index], c->wire_id);
    o->state = OUT_HELLO; o->resend = RESEND_FIRST; o->deadline = h->now + CONNECT_TIME;
    send_hello(h, c);
}

static void finish(host *h, conn *c) {
    outgoing *const o = c->out;
    sec_session s;
    if (sec_client_finish(&o->cl, o->finish, &s) < 0) { drop(h, c, NET_PROTOCOL, "", 0); return; }
    memcpy(c->key, o->cl.server_key, SEC_KEY);
    c->has_key = 1;
    c->ch = make_chan(h, c, &s);
    sec_wipe(&s, sizeof s);
    o->state = OUT_FINISH; o->resend = RESEND_FIRST; o->deadline = h->now + CONNECT_TIME;
    net_send(h->sock, &c->addr, o->finish, SEC_FINISH_SIZE);
    o->next_send = h->now + o->resend;
}

static void on_reply(host *h, const net_addr *from, const u8 *pkt, int len) {
    char text[CHAN_TEXT];
    for (u32 i = 0; h->out_count && i < h->slot_count; i++) {
        conn *const c = &h->slots[i];
        outgoing *const o = c->out;
        int asked = 0;
        if (c->state != SLOT_OUT || o->state != OUT_HELLO) continue;
        for (int k = 0; k < o->addr_count; k++) asked |= net_addr_same(&o->addrs[k], from);
        if (!asked || (o->locked && !net_addr_same(&c->addr, from))) continue;
        const sec_step step = sec_client_receive(&o->cl, pkt, len);
        if (step == SEC_NONE) continue;
        o->locked = 1; c->addr = *from;
        switch (step) {
        case SEC_HELLO: o->resend = RESEND_FIRST; send_hello(h, c); break;
        case SEC_WORK: job_start(h, c, JOB_WORK); break;
        case SEC_PASSWORD:
            if (o->password[0]) job_start(h, c, JOB_PASSWORD);
            else { const u8 none[32] = { 0 }; sec_client_password(&o->cl, none); finish(h, c); }   /* the server will say no, and it is the server that says it */
            break;
        case SEC_FINISH: finish(h, c); break;
        default:
            if (o->cl.reason == NET_BUSY && h->now < o->give_up) {
                /* The server has its hands full, perhaps with others behind our own address: ask again shortly */
                u32 spread;
                sec_random(&spread, sizeof spread);
                o->state = OUT_WAIT; o->next_send = h->now + 200000 + spread % 400000;
                break;
            }
            text[0] = 0;
            if (o->cl.reason == NET_VERSION) snprintf(text, sizeof text, "the server speaks version %u, we speak %u", o->cl.server_version, SEC_VERSION);
            drop(h, c, o->cl.reason, text, o->cl.reason != NET_KEY_CHANGED);   /* that one is our own decision */
        }
        return;
    }
}

static void out_tick(host *h, conn *c) {
    outgoing *const o = c->out;
    switch (o->state) {
    case OUT_LOOKUP: {
        const int n = net_lookup_poll(o->lookup, o->addrs, COUNT(o->addrs));
        if (n < 0) { drop(h, c, NET_LOOKUP, "", 0); return; }
        if (!n) return;
        o->addr_count = n;
        c->addr = o->addrs[0];
        net_lookup_free(o->lookup); o->lookup = 0;
        o->give_up = h->now + 2 * CONNECT_TIME;
        attempt(h, c, 0);
        return;
    }
    case OUT_JOB:
        if (atomic_load(&o->job->state) != JOB_DONE) return;
        job *const j = o->job;
        o->job = 0;
        const int ok = j->ok, kind = j->kind;
        if (ok && kind == JOB_WORK) sec_client_work(&o->cl, j->nonce);
        if (ok && kind == JOB_PASSWORD) sec_client_password(&o->cl, j->key);
        sec_wipe(j, sizeof *j); free(j);
        if (!ok) { drop(h, c, kind == JOB_WORK ? NET_WORK : NET_PASSWORD, "", 0); return; }
        if (kind == JOB_PASSWORD) { finish(h, c); return; }
        o->state = OUT_HELLO; o->resend = RESEND_FIRST; o->deadline = h->now + CONNECT_TIME;
        send_hello(h, c);
        return;
    case OUT_WAIT:
        if (h->now >= o->next_send) attempt(h, c, o->tried_work);
        return;
    case OUT_HELLO:
        if (h->now >= o->deadline) drop(h, c, NET_TIMEOUT, "", 0);
        else if (h->now >= o->next_send) send_hello(h, c);
        return;
    case OUT_FINISH:
        if (h->now >= o->deadline) drop(h, c, NET_TIMEOUT, "", 0);
        else if (h->now >= o->next_send) {
            net_send(h->sock, &c->addr, o->finish, SEC_FINISH_SIZE);
            o->next_send = h->now + o->resend;
            o->resend = o->resend * 3 / 2 > RESEND_MAX ? RESEND_MAX : o->resend * 3 / 2;
        }
        return;
    default: return;
    }
}

host_conn host_connect(host *h, const char *address, u16 default_port, const char *password, const u8 *pinned) {
    int index = 0;
    while (index < HOST_OUT && atomic_load(&h->out_ids[index])) index++;
    conn *const c = index < HOST_OUT ? slot_new(h, SLOT_OUT) : 0;
    outgoing *const o = c ? calloc(1, sizeof *o) : 0;
    if (!o) { if (c) *c = (conn){ 0 }; return 0; }
    c->out = o;
    o->index = index; o->state = OUT_LOOKUP;
    o->lookup = net_lookup_start(address, default_port);
    snprintf(o->password, sizeof o->password, "%s", password ? password : "");
    if (pinned) { memcpy(o->pinned, pinned, SEC_KEY); o->has_pin = 1; }
    atomic_store(&h->out_ids[index], ~0u);              /* taken; the real number follows with the first hello */
    h->out_count++;
    return c->id;
}

/* --- packets of connections --- */

/* A refusal that needs more from us than we gave: pay the work the server wants and ask once more */
static int try_again(host *h, conn *c, int reason, int by_peer) {
    outgoing *const o = c->out;
    if (c->state != SLOT_OUT || o->state != OUT_FINISH || reason != NET_WORK || !by_peer || o->tried_work) return 0;
    o->tried_work = 1;
    chan_destroy(c->ch); c->ch = 0;
    attempt(h, c, 1);
    return 1;
}

static void check_closed(host *h, conn *c) {
    const char *text = "";
    int by_peer = 0;
    if (!c->ch || chan_state(c->ch) != CHAN_CLOSED || (c->state != SLOT_LIVE && c->state != SLOT_OUT)) return;
    const int reason = chan_reason(c->ch, &text, &by_peer);
    if (!try_again(h, c, reason, by_peer)) drop(h, c, reason, text, by_peer);
}

static void send_due(host *h, conn *c, i64 now) {
    u8 pkt[NET_MAX_PACKET];
    for (int k = 0, len; k < PER_FLUSH && (len = chan_pack(c->ch, now, pkt)) > 0; k++) if (net_send(h->sock, &c->addr, pkt, len)) break;
}

static void on_data(host *h, const net_addr *from, const u8 *pkt, int len, i64 when) {
    u8 probe[64];
    conn *const c = by_wire(h, sec_packet_id(pkt));
    if (!c || !c->ch || (c->state != SLOT_LIVE && c->state != SLOT_OUT)) return;
    h->cur_from = from;
    if (!net_addr_same(from, &c->addr)) {
        /* Our own client from a new address, or somebody replaying its packets from elsewhere? A genuine packet newer
         * than all before is worth one small question to that address. We keep sending to the old one until the answer comes. */
        const sec_session *const s = chan_session(c->ch);
        const u64 newest = s->rx_max;
        const int any = s->rx_any;
        if (c->state != SLOT_LIVE || !bucket_take(&c->moves, when, 4, 8) || chan_receive(c->ch, when, pkt, len)) return;
        if (net_addr_same(from, &c->addr) || (any && s->rx_max == newest)) { check_closed(h, c); return; }
        if (!c->cand_active || !net_addr_same(&c->cand, from)) { c->cand = *from; c->cand_active = 1; c->probe_next = 0; sec_random(&c->cand_token, sizeof c->cand_token); }
        if (when >= c->probe_next) {
            const int n = chan_probe(c->ch, when, c->cand_token, probe);
            if (n > 0 && n <= len) net_send(h->sock, from, probe, n);          /* never more than what came */
            c->probe_next = when + PROBE_EVERY;
        }
        check_closed(h, c);
        return;
    }
    if (!bucket_take(&c->rate, when, h->cfg.conn_rate, h->cfg.conn_burst)) { c->refused++; return; }
    if (chan_receive(c->ch, when, pkt, len)) return;
    if (c->state == SLOT_OUT && c->out->state == OUT_FINISH && chan_state(c->ch) == CHAN_OPEN) {
        c->out->state = OUT_OPEN;                        /* the server has taken us in: only it could have sent this */
        c->since = c->win_time = h->now;
        push(h, HOST_CONNECTED, c);
    }
    /* An acknowledgement names 33 packets: when many arrive between two looks at the socket, answers leave in between */
    if (chan_ack_due(c->ch) && usable(c)) send_due(h, c, h->now);
    check_closed(h, c);
}

/* --- looking for servers --- */

static void ask(host *h, const net_addr *to, int count, int broadcast) {
    u8 pkt[HOST_QUERY_SIZE] = { SEC_PKT_QUERY };
    memcpy(pkt + Q_MAGIC, query_magic, 4);
    sec_random(pkt + Q_NONCE, 8);
    h->asked[h->asked_next % ASKED].used = 1; h->asked[h->asked_next % ASKED].broadcast = (u8)broadcast; h->asked[h->asked_next % ASKED].time = h->now;
    memcpy(h->asked[h->asked_next++ % ASKED].nonce, pkt + Q_NONCE, 8);
    atomic_store(&h->replies_wanted, 1);
    for (int i = 0; i < count; i++) net_send(h->sock, &to[i], pkt, sizeof pkt);
    net_flush(h->sock);
}
void host_discover(host *h, u16 port) {
    net_addr to[16];
    h->now = net_now(h->sock);
    h->found_count = 0;
    ask(h, to, net_lan_targets(h->sock, to, COUNT(to), port), 1);
}
void host_query(host *h, const net_addr *to) { h->now = net_now(h->sock); ask(h, to, 1, 0); }

static void on_info(host *h, const net_addr *from, const u8 *pkt, int len) {
    host_info info = { .addr = *from };
    int which = -1;
    if (len != HOST_INFO_SIZE) return;
    for (int i = 0; i < ASKED; i++) if (h->asked[i].used && h->now - h->asked[i].time <= ASK_LIFE && !memcmp(h->asked[i].nonce, pkt + I_NONCE, 8)) which = i;
    if (which < 0 || pkt[I_NAME_LEN] >= HOST_NAME || !sec_verify(pkt + I_KEY, INFO_LABEL, pkt, I_SIG, pkt + I_SIG)) return;
    memcpy(info.key, pkt + I_KEY, SEC_KEY);
    if (h->asked[which].broadcast) {
        /* One server reached by several ways is one server */
        for (u32 i = 0; i < h->found_count; i++) if (!memcmp(h->found[i], info.key, SEC_KEY)) return;
        if (h->found_count == FOUND) return;
        memcpy(h->found[h->found_count++], info.key, SEC_KEY);
    }
    clean(info.name, sizeof info.name, (const char *)pkt + I_NAME, pkt[I_NAME_LEN]);
    info.version = (u16)get16(pkt + I_VERSION); info.players = (u16)get16(pkt + I_PLAYERS); info.slots = (u16)get16(pkt + I_SLOTS);
    info.password = pkt[I_FLAGS] & 1;
    info.same_content = info.version == SEC_VERSION && !memcmp(pkt + I_APP, h->cfg.app_hash, SEC_APP_HASH);
    info.ping_ms = (float)(h->now - h->asked[which].time) * 1e-3f;
    push(h, HOST_FOUND, 0)->e.info = keep(h, &info, sizeof info);
}

/* --- the round --- */

static void handle(host *h, const net_addr *from, const u8 *pkt, int len, i64 when) {
    if (len < 1) return;
    switch (pkt[0] & 15) {
    case SEC_PKT_DATA: if (len >= SEC_OVERHEAD) on_data(h, from, pkt, len, when); break;
    case SEC_PKT_HELLO: if (h->cfg.listen && len == SEC_HELLO_SIZE) on_hello(h, from, pkt, len); break;
    case SEC_PKT_FINISH: if (h->cfg.listen && len == SEC_FINISH_SIZE) on_finish(h, from, pkt, len); break;
    case SEC_PKT_COOKIE: case SEC_PKT_REFUSE: case SEC_PKT_ACCEPT: on_reply(h, from, pkt, len); break;
    case SEC_PKT_INFO: on_info(h, from, pkt, len); break;
    default: break;
    }
}

void host_flush(host *h) {
    const i64 now = net_now(h->sock);
    for (u32 i = 0; i < h->slot_count; i++) {
        conn *const c = &h->slots[i];
        if (!c->ch || (c->state != SLOT_LIVE && !(c->state == SLOT_OUT && c->out->state == OUT_OPEN))) continue;
        send_due(h, c, now);
        check_closed(h, c);
    }
    net_flush(h->sock);
}

void host_update(host *h) {
    u8 pkt[NET_MAX_PACKET];
    net_addr from;
    i64 when = 0;
    h->now = net_now(h->sock);
    if (h->q_read == h->q_count) {
        /* Everything was read: what the events pointed at can go, and so can the connections that ended */
        for (u32 i = 0; i < h->q_count; i++) free(h->q[i].heap);
        h->q_read = h->q_count = 0;
        while (h->blocks && h->blocks->next) { block *const b = h->blocks; h->blocks = b->next; free(b); }
        if (h->blocks) h->blocks->used = 0;
        for (u32 i = 0; i < h->slot_count; i++) if (h->slots[i].state == SLOT_DEAD) slot_free(h, &h->slots[i]);
    }
    for (int n = 0, len; n < PER_UPDATE && (len = net_recv(h->sock, &from, pkt, sizeof pkt, &when)) > 0; n++) handle(h, &from, pkt, len, when > 0 && when <= h->now ? when : h->now);
    h->cur_from = 0;

    u32 wanted = 0;
    for (int i = 0; i < ASKED; i++) wanted |= h->asked[i].used && h->now - h->asked[i].time <= ASK_LIFE;
    for (u32 i = 0; i < h->slot_count; i++) {
        conn *const c = &h->slots[i];
        switch (c->state) {
        case SLOT_PENDING: case SLOT_REFUSED: if (h->now - c->since > PENDING_LIFE) forget_pending(h, c); break;
        case SLOT_OUT:
            out_tick(h, c);
            if (c->state == SLOT_OUT && c->out->state < OUT_FINISH) wanted = 1;
            break;
        default: break;
        }
        if (c->ch && h->now - c->win_time >= 1000000 && (c->state == SLOT_LIVE || c->state == SLOT_OUT)) {
            chan_stats st;
            chan_get_stats(c->ch, &st);
            const u64 v[4] = { st.rx_packets, st.rx_bytes, st.tx_packets, st.tx_bytes };
            const float span = (float)(h->now - c->win_time) * 1e-6f;
            for (int k = 0; k < 4; k++) { c->per_s[k] = (float)(v[k] - c->win[k]) / span; c->win[k] = v[k]; }
            c->win_time = h->now;
        }
    }
    atomic_store(&h->replies_wanted, wanted);
    host_flush(h);
}

/* --- making and ending --- */

host *host_create(const host_config *cfg) {
    if (sec_init() || !cfg->identity) return 0;
    host *const h = calloc(1, sizeof *h);
    if (!h) return 0;
    h->cfg = *cfg;
    h->id = *cfg->identity;
    h->cfg.identity = &h->id; h->cfg.password = h->cfg.name = h->cfg.bind = h->cfg.sim_addr = 0;
    if (!cfg->listen) h->cfg.max_conns = h->cfg.reserved = 0;
    if (h->cfg.max_conns > 2048) h->cfg.max_conns = 2048;
    if (h->cfg.reserved > 256) h->cfg.reserved = 256;
    h->pending_max = h->cfg.listen ? (u32)clampi(h->cfg.max_conns, 32, 1024) : 0;
    h->slot_count = (u32)h->cfg.max_conns + h->cfg.reserved + h->pending_max + 2 * HOST_OUT;
    h->slots = calloc(h->slot_count, sizeof *h->slots);
    h->live = calloc(MAX_SLOTS, sizeof *h->live);
    h->addrs = calloc(ADDR_TABLE, sizeof *h->addrs);
    if (!h->slots || !h->live || !h->addrs) { host_destroy(h); return 0; }
    sec_random(h->addr_key, sizeof h->addr_key);
    clean(h->name, sizeof h->name, cfg->name ? cfg->name : "", cfg->name ? strlen(cfg->name) : 0);
    if (cfg->listen) {
        sec_server_init(&h->sv, &h->id, cfg->app_hash);
        if (sec_server_password(&h->sv, cfg->password)) { host_destroy(h); return 0; }
        host_set_work(h, cfg->work_bits);
    }
    /* From here on packets can arrive, on a server from another thread */
    if (cfg->sim) h->sock = net_sim_open(cfg->sim, cfg->sim_addr, cfg->listen ? filter : 0, h);
    else h->sock = net_open(&(net_config){ .bind = cfg->bind, .port = cfg->port, .threaded = cfg->listen, .broadcast = !cfg->listen, .filter = cfg->listen ? filter : 0, .filter_ctx = h });
    if (!h->sock) { host_destroy(h); return 0; }
    h->inline_jobs = (u8)net_simulated(h->sock);
    h->now = net_now(h->sock);
    return h;
}

void host_destroy(host *h) {
    u8 pkt[NET_MAX_PACKET];
    if (!h) return;
    if (h->sock) {
        const i64 now = net_now(h->sock);
        for (u32 i = 0; i < h->slot_count; i++) {
            conn *const c = &h->slots[i];
            if (!usable(c)) continue;
            chan_close(c->ch, now, NET_SHUTDOWN, "");
            const int len = chan_pack(c->ch, now, pkt);
            if (len > 0) net_send(h->sock, &c->addr, pkt, len);
        }
        net_close(h->sock);                              /* lets the goodbyes leave, and stops the thread that reads our tables */
    }
    for (u32 i = 0; h->slots && i < h->slot_count; i++) if (h->slots[i].state != SLOT_FREE) slot_free(h, &h->slots[i]);
    for (u32 i = 0; i < h->q_count; i++) free(h->q[i].heap);
    while (h->blocks) { block *const b = h->blocks; h->blocks = b->next; free(b); }
    free(h->q); free(h->slots); free(h->live); free(h->addrs);
    sec_wipe(h, sizeof *h);
    free(h);
}

/* --- the rest of the interface --- */

int host_send(host *h, host_conn id, int stream, const void *data, u32 len) { conn *const c = by_id(h, id); return usable(c) ? chan_send(c->ch, stream, data, len) : -1; }
int host_send_owned(host *h, host_conn id, int stream, u8 *data, u32 len) {
    conn *const c = by_id(h, id);
    if (!usable(c)) { free(data); return -1; }
    return chan_send_owned(c->ch, stream, data, len);
}
int host_send_unreliable(host *h, host_conn id, const void *data, u32 len, u32 tag) { conn *const c = by_id(h, id); return usable(c) ? chan_send_unreliable(c->ch, data, len, tag) : -1; }
int host_budget(const host *h, host_conn id) { const conn *const c = by_id(h, id); return usable(c) ? chan_budget(c->ch) : 0; }
int host_open(const host *h, host_conn id) { return usable(by_id(h, id)); }

void host_kick(host *h, host_conn id, int reason, const char *text) {
    conn *const c = by_id(h, id);
    if (!c || (c->state != SLOT_LIVE && c->state != SLOT_OUT)) return;
    if (!reason) reason = c->state == SLOT_OUT ? NET_CLOSED : NET_KICKED;
    if (usable(c)) chan_close(c->ch, net_now(h->sock), reason, text);   /* the event follows when the goodbye is out */
    else if (!c->ch || chan_state(c->ch) == CHAN_OPEN) drop(h, c, reason, text, 0);   /* never got as far as a connection */
}

const u8 *host_key(const host *h, host_conn id) { const conn *const c = by_id(h, id); return c && c->has_key ? c->key : 0; }
int host_role(const host *h, host_conn id) { const conn *const c = by_id(h, id); return c ? c->role : -1; }
void host_set_role(host *h, host_conn id, u8 role) { conn *const c = by_id(h, id); if (c) c->role = role; }
const net_addr *host_addr(const host *h, host_conn id) { const conn *const c = by_id(h, id); return c ? &c->addr : 0; }
void host_gap_reset(host *h, host_conn id) { conn *const c = by_id(h, id); if (c && c->ch) chan_gap_reset(c->ch); }
void host_malformed(host *h, host_conn id) { conn *const c = by_id(h, id); if (c && c->ch) chan_malformed(c->ch); }
int host_sending(const host *h, host_conn id, int stream, u32 *done, u32 *total) { const conn *const c = by_id(h, id); return c && c->ch ? chan_sending(c->ch, stream, done, total) : 0; }
int host_count(const host *h) { return (int)h->live_count; }
net_socket *host_socket(host *h) { return h->sock; }
void host_set_work(host *h, int bits) { atomic_store(&h->sv.work_bits, (u8)clampi(bits, 0, SEC_WORK_MAX)); }

int host_get_stats(const host *h, host_conn id, host_stats *out) {
    const conn *const c = by_id(h, id);
    if (!c || !c->ch) return -1;
    *out = (host_stats){ .rx_packets_s = c->per_s[0], .rx_bytes_s = c->per_s[1], .tx_packets_s = c->per_s[2], .tx_bytes_s = c->per_s[3],
                         .refused = c->refused, .moved = c->moved, .age = net_now(h->sock) - c->since };
    chan_get_stats(c->ch, &out->chan);
    return 0;
}

void host_get_totals(const host *h, host_totals *out) {
    *out = h->n;
    out->stranger_limited = atomic_load(&h->n_limited); out->unknown_id = atomic_load(&h->n_unknown); out->queries = atomic_load(&h->n_queries);
}
