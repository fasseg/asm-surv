/* Servers and clients in a simulated network, then once over real UDP on this machine. */
#include "net/host.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

enum { SLOTS = 4096, PEERS = 200, PORT = 7777 };
typedef struct peer {
    host *h;
    sec_identity id;
    host_conn conn, last, gone;      /* a client's own connection; the newest and the last ended one */
    int connected, disconnected, reason, by_peer, found, idle;
    char text[CHAN_TEXT];
    u32 in[CHAN_STREAMS + 1], delivered, lost, broken, progress;
    u32 (*next)[CHAN_STREAMS];       /* per connection and stream: the number the next reliable message must carry */
    u32 *loose;                      /* unreliable messages per connection */
    host_info info[8];
    host_conn conns[SLOTS];          /* by slot: who is connected */
    u8 *big; u32 big_len;
} peer;

static net_sim *g_world;
static peer *g_peers[PEERS];
static int g_peer_count;
static u8 g_app[SEC_APP_HASH] = "content and build of the test";

static void drain(peer *p) {
    host_event e;
    while (host_next(p->h, &e)) {
        const u32 slot = e.conn & (SLOTS - 1);
        u32 number = 0;
        switch (e.type) {
        case HOST_CONNECTED: p->connected++; p->last = e.conn; p->conns[slot] = e.conn; memset(p->next[slot], 0, sizeof p->next[slot]); p->loose[slot] = 0; break;
        case HOST_DISCONNECTED:
            p->disconnected++; p->reason = e.reason; p->by_peer = e.by_peer; p->gone = e.conn; p->conns[slot] = 0;
            snprintf(p->text, sizeof p->text, "%s", e.text);
            CHECK(host_key(p->h, e.conn) || !p->connected);          /* still readable while the event is handled */
            break;
        case HOST_MESSAGE:
            if (e.len >= 4) memcpy(&number, e.data, 4);
            if (e.stream == CHAN_UNRELIABLE) { p->in[CHAN_STREAMS]++; p->loose[slot]++; break; }
            if (e.len < 4 || number != p->next[slot][e.stream]++) p->broken++;
            for (u32 i = 4; i < e.len; i += e.len > 100000 ? 251 : 1) if (e.data[i] != (u8)(number + i * 7)) { p->broken++; break; }
            p->in[e.stream]++;
            if (e.len > 100000) { free(p->big); p->big = host_take(p->h, &e); p->big_len = e.len; }
            break;
        case HOST_DELIVERED: p->delivered++; break;
        case HOST_LOST: p->lost++; break;
        case HOST_PROGRESS: p->progress++; break;
        case HOST_FOUND: if (p->found < 8) p->info[p->found] = *e.info; p->found++; break;
        default: p->broken++;
        }
    }
}

static host_config config(peer *p, u32 seed, const char *addr, int server) {
    host_config c;
    u8 s[32] = { (u8)seed, (u8)(seed >> 8), 42 };
    memset(p, 0, sizeof *p);
    sec_identity_from_seed(&p->id, s);
    host_defaults(&c, server);
    c.identity = &p->id; c.sim = g_world; c.sim_addr = addr;
    memcpy(c.app_hash, g_app, sizeof g_app);
    return c;
}
static void start(peer *p, const host_config *c) {
    p->next = calloc(SLOTS, sizeof *p->next); p->loose = calloc(SLOTS, sizeof *p->loose);
    p->h = host_create(c);
    CHECK(p->h != 0);
    if (!p->h) exit(1);
    g_peers[g_peer_count++] = p;
}
static void client(peer *p, u32 seed, const char *addr) { const host_config c = config(p, seed, addr, 0); start(p, &c); }
static void unlist(peer *p) { for (int i = 0; i < g_peer_count; i++) if (g_peers[i] == p) g_peers[i] = g_peers[--g_peer_count]; }
static void end(peer *p) {
    unlist(p);
    host_destroy(p->h);
    free(p->next); free(p->loose); free(p->big);
    memset(p, 0, sizeof *p);
}
static void run_by(int ms, int step) {
    for (int t = 0; t < ms; t += step) {
        for (int i = 0; i < g_peer_count; i++) { host_update(g_peers[i]->h); drain(g_peers[i]); }
        net_sim_advance(g_world, step * 1000);
    }
}
static void run(int ms) { run_by(ms, 1); }
static int say(peer *p, host_conn c, int stream, u32 number, u32 len) {
    u8 *const m = malloc(len + 4);
    memcpy(m, &number, 4);
    for (u32 i = 4; i < len; i++) m[i] = (u8)(number + i * 7);
    if (stream != CHAN_UNRELIABLE && len > 100000) return host_send_owned(p->h, c, stream, m, len);
    const int r = stream == CHAN_UNRELIABLE ? host_send_unreliable(p->h, c, m, len, number) : host_send(p->h, c, stream, m, len);
    free(m);
    return r;
}
static void world(u64 seed, float delay) {
    const net_link l = { .delay_ms = delay, .jitter_ms = delay / 4 };
    g_world = net_sim_create(seed);
    net_sim_link(g_world, &l);
    g_peer_count = 0;
}

/* --- who gets in --- */

static struct { u8 banned[SEC_KEY], warden[SEC_KEY], known[SEC_KEY]; int calls; } g_admit;
static int admit(void *ctx, const u8 key[SEC_KEY], const net_addr *from, int *known, u8 *role) {
    (void)ctx; (void)from;
    g_admit.calls++;
    if (!memcmp(key, g_admit.banned, SEC_KEY)) return NET_BANNED;
    if (!memcmp(key, g_admit.warden, SEC_KEY)) { *known = 1; *role = 3; }
    if (!memcmp(key, g_admit.known, SEC_KEY)) *known = 1;
    return NET_OK;
}

static void test_join(void) {
    static peer server, a, b, c, d, e, f, g, w, a2, k;
    host_stats st;
    world(1, 20);
    host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    sc.password = "open sesame"; sc.name = "Test server"; sc.admit = admit;
    start(&server, &sc);
    memset(&g_admit, 0, sizeof g_admit);

    /* The right password, a server never seen before */
    client(&a, 2, "10.0.1.2:1000");
    a.conn = host_connect(a.h, "10.0.0.1:7777", 0, "open sesame", 0);
    CHECK(a.conn && !host_open(a.h, a.conn) && host_send(a.h, a.conn, 0, "x", 1) == -1 && !host_key(a.h, a.conn));
    run(1500);
    const host_conn a_on_server = server.last;
    CHECK(a.connected == 1 && server.connected == 1 && host_open(a.h, a.conn) && host_open(server.h, a_on_server) && host_count(server.h) == 1 && g_admit.calls == 1);
    CHECK(host_key(server.h, a_on_server) && !memcmp(host_key(server.h, a_on_server), a.id.pk, SEC_KEY));
    CHECK(host_key(a.h, a.conn) && !memcmp(host_key(a.h, a.conn), server.id.pk, SEC_KEY));       /* what the caller remembers for next time */
    CHECK(host_role(server.h, a_on_server) == 0 && host_role(server.h, 12345) == -1 && !host_key(server.h, a_on_server ^ 0x1000));

    /* Messages of every kind, both ways */
    for (u32 i = 0; i < 20; i++) { CHECK(!say(&a, a.conn, 0, i, 10 + i * 100)); CHECK(!say(&a, a.conn, 1, i, 5000)); CHECK(!say(&server, a_on_server, 2, i, 50)); }
    for (u32 i = 1; i <= 10; i++) { CHECK(!say(&a, a.conn, CHAN_UNRELIABLE, i, 200)); run(30); }
    CHECK(!say(&server, a_on_server, 3, 0, 300000));
    CHECK(say(&a, a.conn, 3, 0, 300000) == 0);                       /* queued, but a server takes nothing that large: see below */
    run(3000);
    CHECK(server.in[0] == 20 && server.in[1] == 20 && server.in[CHAN_STREAMS] == 10 && a.in[2] == 20 && a.in[3] == 1 && a.big_len == 300000 && a.progress > 200);
    if (getenv("NET_PRINT")) printf("join: delivered %u lost %u broken %u %u in3 %u\n", a.delivered, a.lost, a.broken, server.broken, server.in[3]);
    CHECK(a.delivered == 10 && a.lost == 0 && !a.broken && !server.broken && server.in[3] == 0);
    CHECK(!host_get_stats(server.h, a_on_server, &st) && host_get_stats(server.h, 77, &st) == -1);
    host_get_stats(server.h, a_on_server, &st);
    if (getenv("NET_PRINT")) printf("join: rtt %.2f min %.2f loss %f refused %llu moved %llu age %lld malformed %llu\n", (double)st.chan.rtt_ms, (double)st.chan.rtt_min_ms, (double)st.chan.loss, (unsigned long long)st.refused, (unsigned long long)st.moved, (long long)st.age, (unsigned long long)st.chan.malformed);
    CHECK(st.chan.rtt_ms >= 40 && st.chan.rtt_ms < 62 && st.chan.rtt_min_ms >= 40 && st.chan.loss == 0 && st.refused == 0 && st.moved == 0 && st.age > 4000000);
    CHECK(st.chan.malformed > 200 && st.rx_packets_s > 0 && st.rx_bytes_s > 0 && st.tx_packets_s > 0);   /* the fragments of the message it had no right to send */
    const u64 malformed = st.chan.malformed;
    host_malformed(server.h, a_on_server);
    host_get_stats(server.h, a_on_server, &st);
    CHECK(st.chan.malformed == malformed + 1 && host_open(server.h, a_on_server));       /* counted, never punished here */

    /* Wrong password, no password: the server says so, and only it could have */
    client(&b, 3, "10.0.1.3:1000");
    b.conn = host_connect(b.h, "10.0.0.1", PORT, "open says me", 0);
    client(&c, 4, "10.0.1.4:1000");
    c.conn = host_connect(c.h, "10.0.0.1:7777", 0, 0, 0);
    run(1500);
    CHECK(b.connected == 0 && b.disconnected == 1 && b.reason == NET_PASSWORD && b.by_peer && !host_open(b.h, b.conn));
    CHECK(c.connected == 0 && c.disconnected == 1 && c.reason == NET_PASSWORD && c.by_peer);
    CHECK(server.connected == 1 && g_admit.calls == 1 && host_count(server.h) == 1);

    /* Other content */
    host_config dc = config(&d, 5, "10.0.1.5:1000", 0);
    dc.app_hash[3] ^= 1;
    start(&d, &dc);
    d.conn = host_connect(d.h, "10.0.0.1:7777", 0, "open sesame", 0);
    /* A server that is not the one remembered: we leave before it learns who we are */
    client(&e, 6, "10.0.1.6:1000");
    e.conn = host_connect(e.h, "10.0.0.1:7777", 0, "open sesame", a.id.pk);
    /* The one remembered */
    client(&f, 7, "10.0.1.7:1000");
    f.conn = host_connect(f.h, "10.0.0.1:7777", 0, "open sesame", server.id.pk);
    /* A banned key and a warden's */
    client(&g, 8, "10.0.1.8:1000");
    memcpy(g_admit.banned, g.id.pk, SEC_KEY);
    g.conn = host_connect(g.h, "10.0.0.1:7777", 0, "open sesame", 0);
    run(1500);
    CHECK(d.disconnected == 1 && d.reason == NET_CONTENT && d.by_peer);
    CHECK(e.disconnected == 1 && e.reason == NET_KEY_CHANGED && !e.by_peer && e.connected == 0);
    CHECK(f.connected == 1 && server.connected == 2 && g_admit.calls == 3);     /* a, f and the banned one; never e */
    const host_conn f_on_server = server.last;
    CHECK(g.disconnected == 1 && g.reason == NET_BANNED && g.by_peer && g.connected == 0);
    client(&w, 9, "10.0.1.9:1000");
    memcpy(g_admit.warden, w.id.pk, SEC_KEY);
    w.conn = host_connect(w.h, "10.0.0.1:7777", 0, "open sesame", server.id.pk);
    run(1500);
    CHECK(w.connected == 1 && host_role(server.h, server.last) == 3 && host_count(server.h) == 3);
    host_set_role(server.h, server.last, 5);
    CHECK(host_role(server.h, server.last) == 5);

    /* The same key again: the newer connection stays */
    host_config a2c = config(&a2, 2, "10.0.1.22:1000", 0);
    start(&a2, &a2c);
    a2.conn = host_connect(a2.h, "10.0.0.1:7777", 0, "open sesame", 0);
    run(2000);
    CHECK(a2.connected == 1 && a.disconnected == 1 && a.reason == NET_CLOSED && a.by_peer && !strcmp(a.text, "connected again from elsewhere") && host_count(server.h) == 3);
    CHECK(server.gone == a_on_server && !host_open(server.h, a_on_server) && host_send(server.h, a_on_server, 0, "x", 1) == -1);

    /* Thrown out with a reason; leaving by oneself */
    host_kick(server.h, f_on_server, NET_KICKED, "be nice");
    run(500);
    CHECK(f.disconnected == 1 && f.reason == NET_KICKED && f.by_peer && !strcmp(f.text, "be nice") && server.gone == f_on_server && !server.by_peer);
    host_kick(w.h, w.conn, 0, "good night");
    run(500);
    CHECK(w.disconnected == 1 && !w.by_peer && server.reason == NET_CLOSED && server.by_peer && !strcmp(server.text, "good night") && host_count(server.h) == 1);

    /* Gone without a word */
    client(&k, 10, "10.0.1.10:1000");
    k.conn = host_connect(k.h, "10.0.0.1:7777", 0, "open sesame", 0);
    run(1500);
    CHECK(k.connected == 1 && host_count(server.h) == 2);
    unlist(&a2);
    const int before = server.disconnected;
    run(9000);
    CHECK(server.disconnected == before);
    run(2500);
    CHECK(server.disconnected == before + 1 && server.reason == NET_TIMEOUT && !server.by_peer && host_count(server.h) == 1);

    /* Somebody who speaks another version gets a short, readable no */
    {
        sec_client cl;
        u8 pkt[NET_MAX_PACKET];
        net_addr to, from;
        net_socket *const raw = net_sim_open(g_world, "10.0.9.9:5", 0, 0);
        net_addr_parse(&to, "10.0.0.1:7777", 0);
        sec_client_start(&cl, &a.id, g_app, 0, 0);
        sec_client_hello(&cl, pkt);
        pkt[5] = 2;
        net_send(raw, &to, pkt, SEC_HELLO_SIZE);
        run(100);
        const int len = net_recv(raw, &from, pkt, sizeof pkt, 0);
        CHECK(len == SEC_REFUSE_SIZE && pkt[0] == SEC_PKT_REFUSE && pkt[9] == NET_VERSION && pkt[10] == SEC_VERSION && sec_client_receive(&cl, pkt, len) == SEC_FAILED && cl.reason == NET_VERSION);
        CHECK(!strcmp(net_reason_text(NET_VERSION), net_reason_text(cl.reason)) && strlen(net_reason_text(NET_PASSWORD)) > 5);
        net_close(raw);
    }

    /* The server closes: everybody is told */
    end(&server);
    run(300);
    CHECK(k.disconnected == 1 && k.reason == NET_SHUTDOWN && k.by_peer);
    end(&a); end(&b); end(&c); end(&d); end(&e); end(&f); end(&g); end(&w); end(&k);
    g_peers[g_peer_count++] = &a2; end(&a2);
    net_sim_destroy(g_world);
}

static void test_full_and_work(void) {
    static peer server, c[6];
    host_totals n;
    world(2, 10);
    host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    sc.max_conns = 2; sc.reserved = 1; sc.admit = admit;
    start(&server, &sc);
    memset(&g_admit, 0, sizeof g_admit);
    for (int i = 0; i < 6; i++) { char addr[32]; snprintf(addr, sizeof addr, "10.0.2.%d:99", i + 1); client(&c[i], 20 + (u32)i, addr); }
    memcpy(g_admit.warden, c[3].id.pk, SEC_KEY);
    for (int i = 0; i < 3; i++) { c[i].conn = host_connect(c[i].h, "10.0.0.1:7777", 0, 0, 0); run(500); }
    /* Two places and one kept free for those with a role */
    CHECK(c[0].connected && c[1].connected && !c[2].connected && c[2].reason == NET_FULL && c[2].by_peer && host_count(server.h) == 2);
    c[3].conn = host_connect(c[3].h, "10.0.0.1:7777", 0, 0, 0);
    run(500);
    CHECK(c[3].connected == 1 && host_count(server.h) == 3);
    c[4].conn = host_connect(c[4].h, "10.0.0.1:7777", 0, 0, 0);
    run(500);
    CHECK(!c[4].connected && c[4].reason == NET_FULL && c[4].by_peer);
    host_kick(c[0].h, c[0].conn, 0, 0); host_kick(c[1].h, c[1].conn, 0, 0);
    run(500);
    CHECK(host_count(server.h) == 1);
    /* Work for keys the server does not know: the client pays it without bothering the player, a known key is let off */
    host_set_work(server.h, 10);
    host_get_totals(server.h, &n);
    const u64 refused = n.refused, joined = n.joined;
    memcpy(g_admit.known, c[5].id.pk, SEC_KEY);
    c[5].conn = host_connect(c[5].h, "10.0.0.1:7777", 0, 0, 0);
    run(500);
    host_get_totals(server.h, &n);
    if (getenv("NET_PRINT")) printf("work: connected %d reason %d refused %llu (was %llu) joined %llu (was %llu)\n", c[5].connected, c[5].reason, (unsigned long long)n.refused, (unsigned long long)refused, (unsigned long long)n.joined, (unsigned long long)joined);
    CHECK(c[5].connected == 1 && n.refused == refused && n.joined == joined + 1);
    host_kick(c[5].h, c[5].conn, 0, 0);
    run(500);
    c[4].connected = c[4].disconnected = 0;
    c[4].conn = host_connect(c[4].h, "10.0.0.1:7777", 0, 0, 0);
    run(1500);
    host_get_totals(server.h, &n);
    if (getenv("NET_PRINT")) printf("work: connected %d disconnected %d reason %d refused %llu joined %llu\n", c[4].connected, c[4].disconnected, c[4].reason, (unsigned long long)n.refused, (unsigned long long)n.joined);
    CHECK(c[4].connected == 1 && c[4].disconnected == 0 && n.refused == refused + 1 && n.joined == joined + 2);   /* asked once without, then with */
    end(&server);
    for (int i = 0; i < 6; i++) end(&c[i]);
    net_sim_destroy(g_world);
}

/* A whole flat behind one address joins at the same moment: more than the server lets one address start at once */
static void test_crowd(void) {
    enum { N = 24 };
    static peer server, c[N];
    world(7, 10);
    const host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    start(&server, &sc);
    for (u32 i = 0; i < N; i++) {
        char addr[32];
        snprintf(addr, sizeof addr, "10.0.7.1:%u", 1000 + i);
        client(&c[i], 60 + i, addr);
        c[i].conn = host_connect(c[i].h, "10.0.0.1:7777", 0, 0, 0);
    }
    int ms = 0, up = 0;
    for (; ms < 15000 && up < N; ms += 50) { run(50); up = 0; for (int i = 0; i < N; i++) up += c[i].connected; }
    host_totals n;
    host_get_totals(server.h, &n);
    CHECK(up == N && host_count(server.h) == N && n.busy > 0);
    for (int i = 0; i < N; i++) CHECK(c[i].disconnected == 0);
    printf("test_net_host: %d clients behind one address all joined after %.1f s; %llu of them were asked to wait, %llu packets over the address's allowance\n", N, ms * 1e-3, (unsigned long long)n.busy, (unsigned long long)n.stranger_limited);
    end(&server);
    for (int i = 0; i < N; i++) end(&c[i]);
    net_sim_destroy(g_world);
}

/* The last message of a handshake only counts from the address that began it */
static void test_other_address(void) {
    static peer server;
    host_totals n;
    net_addr to, who;
    u8 pkt[NET_MAX_PACKET], finish[SEC_FINISH_SIZE], seed[32] = { 99 };
    sec_client cl;
    sec_session s;
    sec_identity id;
    world(8, 5);
    const host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    start(&server, &sc);
    net_addr_parse(&to, "10.0.0.1:7777", 0);
    net_socket *const raw = net_sim_open(g_world, "10.6.6.6:66", 0, 0), *const other = net_sim_open(g_world, "10.7.7.7:77", 0, 0);
    sec_identity_from_seed(&id, seed);
    sec_client_start(&cl, &id, g_app, 0, 0);
    sec_client_hello(&cl, pkt);
    net_send(raw, &to, pkt, SEC_HELLO_SIZE);
    run(20);
    int len = net_recv(raw, &who, pkt, sizeof pkt, 0);
    CHECK(len == SEC_COOKIE_SIZE && sec_client_receive(&cl, pkt, len) == SEC_HELLO);
    sec_client_hello(&cl, pkt);
    net_send(raw, &to, pkt, SEC_HELLO_SIZE);
    run(20);
    len = net_recv(raw, &who, pkt, sizeof pkt, 0);
    CHECK(len == SEC_ACCEPT_SIZE && sec_client_receive(&cl, pkt, len) == SEC_FINISH);
    CHECK(sec_client_finish(&cl, finish, &s) == SEC_FINISH_SIZE);
    net_send(other, &to, finish, SEC_FINISH_SIZE);
    run(50);
    host_get_totals(server.h, &n);
    CHECK(n.joined == 0 && host_count(server.h) == 0 && server.connected == 0 && net_recv(other, &who, pkt, sizeof pkt, 0) <= 0);
    net_send(raw, &to, finish, SEC_FINISH_SIZE);
    run(50);
    host_get_totals(server.h, &n);
    CHECK(n.joined == 1 && host_count(server.h) == 1 && server.connected == 1 && !memcmp(host_key(server.h, server.last), id.pk, SEC_KEY));
    net_close(raw); net_close(other);
    end(&server);
    net_sim_destroy(g_world);
}

/* --- strangers --- */

enum { ASKS = 1 << 16 };
static struct { net_addr server; int check; u64 to_server, from_server, bytes_in, bytes_out; int largest, bad; struct { net_addr who; int len; } asked[ASKS]; int type_count[16]; } g_tap;
static int tap(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len) {
    (void)ctx;
    const net_addr *const other = net_addr_same(to, &g_tap.server) ? from : to;
    u32 at = (u32)hash_bytes(other, sizeof *other, 5) & (ASKS - 1);
    while (g_tap.asked[at].len && !net_addr_same(&g_tap.asked[at].who, other)) at = (at + 1) & (ASKS - 1);
    if (other == from) { g_tap.to_server++; g_tap.bytes_in += (u64)*len; g_tap.asked[at].who = *from; g_tap.asked[at].len = *len; return 1; }
    g_tap.from_server++; g_tap.bytes_out += (u64)*len;
    g_tap.type_count[data[0] & 15]++;
    if (*len > g_tap.largest) g_tap.largest = *len;
    if (g_tap.check && *len > g_tap.asked[at].len) g_tap.bad++;       /* an answer larger than what asked for it */
    return 1;
}

static void test_strangers(void) {
    static peer server, good;
    host_totals n;
    net_addr from, to;
    u8 pkt[NET_MAX_PACKET];
    sec_client cl;
    rng r = rng_seed(5);
    world(3, 5);
    const host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    start(&server, &sc);
    memset(&g_tap, 0, sizeof g_tap);
    net_addr_parse(&g_tap.server, "10.0.0.1:7777", 0);
    to = g_tap.server;
    g_tap.check = 1;
    net_sim_tap(g_world, tap, 0);
    sec_client_start(&cl, &server.id, g_app, 0, 0);
    sec_client_hello(&cl, pkt);

    /* Hellos from addresses that are not there: a short answer each, and nothing remembered */
    for (int i = 0; i < 20000; i++) {
        from = (net_addr){ .ip = { [10] = 0xff, [11] = 0xff, (u8)(11 + i % 200), (u8)(i >> 8), (u8)i, 7 }, .port = (u16)(1 + i % 60000) };
        for (int k = 7; k < 79; k++) pkt[k] = (u8)rng_u32(&r);
        memcpy(pkt + 15, g_app, SEC_APP_HASH);
        pkt[79] = i % 4 == 0;                                          /* some with a made-up cookie */
        for (int k = 80; k < 100; k++) pkt[k] = pkt[79] ? (u8)rng_u32(&r) : 0;
        net_sim_inject(g_world, &from, &to, pkt, SEC_HELLO_SIZE);
        if (i % 100 == 0) run(1);
    }
    run(200);
    host_get_totals(server.h, &n);
    CHECK(g_tap.from_server == 20000 && g_tap.type_count[SEC_PKT_COOKIE] == 20000 && g_tap.largest == SEC_COOKIE_SIZE && g_tap.bad == 0);
    CHECK(n.accepted == 0 && n.joined == 0 && host_count(server.h) == 0 && n.stranger_limited == 0);
    printf("test_net_host: 20000 hellos from made-up addresses: %llu bytes in, %llu bytes out, no handshake started\n", (unsigned long long)g_tap.bytes_in, (unsigned long long)g_tap.bytes_out);

    /* One address shouting: answered up to its allowance, then ignored */
    net_addr_parse(&from, "10.5.5.5:555", 0);
    const u64 answered = g_tap.from_server;
    for (int i = 0; i < 3000; i++) { pkt[7] = (u8)i; pkt[8] = (u8)(i >> 8); net_sim_inject(g_world, &from, &to, pkt, SEC_HELLO_SIZE); if (i % 3 == 0) run(1); }
    run(100);
    host_get_totals(server.h, &n);
    CHECK(g_tap.from_server - answered <= 60 + 20 * 1.2 && g_tap.from_server - answered >= 60 && n.stranger_limited >= 2900 && n.accepted == 0);

    /* Noise of every kind and length */
    const u64 unknown = n.unknown_id;
    for (int i = 0; i < 30000; i++) {
        const int len = 1 + (int)rng_below(&r, 1200);
        from = (net_addr){ .ip = { [10] = 0xff, [11] = 0xff, 172, (u8)(i >> 8), (u8)i, 9 }, .port = 4000 };
        for (int k = 0; k < (len < 200 ? len : 200); k++) pkt[k] = (u8)rng_u32(&r);
        if (i % 3 == 0) pkt[0] = (u8)(1 + i % 8);
        if (i % 6 == 0) { memcpy(pkt + 1, "ASRV", 4); pkt[5] = 1; pkt[6] = 0; }
        net_sim_inject(g_world, &from, &to, pkt, i % 50 == 0 ? SEC_HELLO_SIZE : i % 50 == 1 ? SEC_FINISH_SIZE : i % 50 == 2 ? HOST_QUERY_SIZE : len);
        if (i % 100 == 0) run(1);
    }
    run(200);
    host_get_totals(server.h, &n);
    if (getenv("NET_PRINT")) printf("noise: bad %d accepted %llu unknown %llu (+%llu) bad_finish %llu limited %llu\n", g_tap.bad, (unsigned long long)n.accepted, (unsigned long long)n.unknown_id, (unsigned long long)(n.unknown_id - unknown), (unsigned long long)n.bad_finish, (unsigned long long)n.stranger_limited);
    CHECK(g_tap.bad == 0 && n.accepted == 0 && n.joined == 0 && n.unknown_id > unknown + 2000 && n.bad_finish == 0);

    /* Somebody real who starts handshakes and never ends them holds a few places, not all, and only for a while */
    net_socket *const raw = net_sim_open(g_world, "10.6.6.6:66", 0, 0);
    for (int round = 0; round < 2; round++) {
        int accepts = 0, busy = 0;
        for (int i = 0; i < 20; i++) {
            net_addr who;
            sec_client_start(&cl, &server.id, g_app, 0, 0);
            sec_client_hello(&cl, pkt);
            net_send(raw, &to, pkt, SEC_HELLO_SIZE);
            run(20);
            int len = net_recv(raw, &who, pkt, sizeof pkt, 0);
            CHECK(len == SEC_COOKIE_SIZE && sec_client_receive(&cl, pkt, len) == SEC_HELLO);
            sec_client_hello(&cl, pkt);
            net_send(raw, &to, pkt, SEC_HELLO_SIZE);
            run(20);
            len = net_recv(raw, &who, pkt, sizeof pkt, 0);
            accepts += len == SEC_ACCEPT_SIZE && pkt[0] == SEC_PKT_ACCEPT;
            busy += len == SEC_REFUSE_SIZE && pkt[9] == NET_BUSY;
            if (i == 0 && len == SEC_ACCEPT_SIZE) {
                /* The same hello again gets the same answer, not a second place */
                u8 again[NET_MAX_PACKET], hello[SEC_HELLO_SIZE];
                sec_client_hello(&cl, hello);
                net_send(raw, &to, hello, SEC_HELLO_SIZE);
                run(20);
                CHECK(net_recv(raw, &who, again, sizeof again, 0) == SEC_ACCEPT_SIZE && !memcmp(again, pkt, SEC_ACCEPT_SIZE));
            }
        }
        host_get_totals(server.h, &n);
        if (getenv("NET_PRINT")) printf("pending: accepts %d busy %d accepted %llu\n", accepts, busy, (unsigned long long)n.accepted);
        CHECK(accepts == 8 && busy == 12 && n.accepted == 8u * ((u32)round + 1) + (u32)round && n.joined == (u32)round);
        if (round == 0) {
            g_tap.check = 0;
            client(&good, 30, "10.0.3.1:1000");
            good.conn = host_connect(good.h, "10.0.0.1:7777", 0, 0, 0);
            run(1000);
            CHECK(good.connected == 1);                                /* others still get in meanwhile */
            run(10500);
        }
    }
    net_close(raw);
    CHECK(g_tap.bad == 0);
    net_sim_tap(g_world, 0, 0);
    end(&server); end(&good);
    net_sim_destroy(g_world);
}

/* --- limits and moving --- */

static struct { net_addr server, spoof, client; int on, busy, probes, probe_max, too_big, pass_on, passed; } g_mirror;
static int mirror(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len) {
    (void)ctx;
    if (net_addr_same(to, &g_mirror.spoof)) {
        g_mirror.probes++;
        if (*len > g_mirror.probe_max) g_mirror.probe_max = *len;
        /* ...and hands the server's question on to the real client, which answers it, from where it really is */
        if (g_mirror.pass_on) { g_mirror.passed++; net_sim_inject(g_world, from, &g_mirror.client, data, *len); }
        return 1;
    }
    if (g_mirror.pass_on && g_mirror.passed) return 1;          /* from then on it only watches: the answer travels alone */
    if (!g_mirror.on || g_mirror.busy || !net_addr_same(to, &g_mirror.server) || net_addr_same(from, &g_mirror.spoof)) return 1;
    /* Somebody on the path copies every packet of the client and gets the copy to the server first, from another address */
    g_mirror.busy = 1;
    net_sim_inject(g_world, &g_mirror.spoof, to, data, *len);
    g_mirror.busy = 0;
    return 1;
}

static void test_limits_and_moving(void) {
    static peer server, a;
    host_stats st;
    world(4, 10);
    host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    sc.conn_rate = 50; sc.conn_burst = 100;
    start(&server, &sc);
    client(&a, 2, "10.0.4.1:1000");
    a.conn = host_connect(a.h, "10.0.0.1:7777", 0, 0, 0);
    run(500);
    CHECK(a.connected == 1);
    const host_conn on_server = server.last;

    /* A thousand packets in a second where fifty are allowed: the excess is dropped and counted, nothing else happens */
    for (u32 i = 0; i < 1000; i++) { say(&a, a.conn, CHAN_UNRELIABLE, 0, 20); host_flush(a.h); run(1); }
    run(300);
    host_get_stats(server.h, on_server, &st);
    CHECK(st.refused > 700 && st.refused < 900 && server.in[CHAN_STREAMS] > 100 && server.in[CHAN_STREAMS] < 300 && host_open(server.h, on_server) && st.chan.malformed == 0);
    const u64 refused = st.refused;
    run(3000);
    for (u32 i = 0; i < 20; i++) CHECK(!say(&a, a.conn, 0, i, 100));
    run(1000);
    host_get_stats(server.h, on_server, &st);
    CHECK(server.in[0] == 20 && st.refused == refused && st.rx_packets_s > 1 && st.rx_packets_s < 60);

    /* Copies of its packets from a made-up address: one small question goes there now and then, the connection stays where it is */
    net_addr_parse(&g_mirror.server, "10.0.0.1:7777", 0);
    net_addr_parse(&g_mirror.spoof, "10.66.66.66:6", 0);
    g_mirror.on = 1; g_mirror.probes = g_mirror.probe_max = 0;
    net_sim_tap(g_world, mirror, 0);
    for (u32 i = 0; i < 40; i++) { CHECK(!say(&a, a.conn, 1, i, 300)); CHECK(!say(&server, on_server, 1, i, 300)); run(50); }
    g_mirror.on = 0;
    run(500);
    host_get_stats(server.h, on_server, &st);
    CHECK(server.in[1] == 40 && a.in[1] == 40 && st.moved == 0 && net_addr_same(host_addr(server.h, on_server), host_addr(a.h, a.conn)) == 0);
    if (getenv("NET_PRINT")) printf("mirror: probes %d max %d replayed %llu\n", g_mirror.probes, g_mirror.probe_max, (unsigned long long)st.chan.replayed);
    CHECK(g_mirror.probes >= 2 && g_mirror.probes <= 10 && g_mirror.probe_max == SEC_OVERHEAD + 12 && st.chan.replayed >= 8 && st.chan.replayed <= 20);   /* past its allowance the copies are not even looked at */
    char text[64];
    CHECK(!strcmp(net_addr_text(host_addr(server.h, on_server), text, sizeof text), "10.0.4.1:1000"));

    /* One copy, and the server's question about it is passed on to the client: the answer is right, but it comes from the
     * old address, and that proves nothing about the new one */
    net_addr_parse(&g_mirror.client, "10.0.4.1:1000", 0);
    g_mirror.on = g_mirror.pass_on = 1;
    for (u32 i = 40; i < 60; i++) { CHECK(!say(&a, a.conn, 2, i - 40, 300)); run(50); }
    g_mirror.on = g_mirror.pass_on = 0;
    run(500);
    host_get_stats(server.h, on_server, &st);
    CHECK(g_mirror.passed == 1 && server.in[2] == 20 && st.moved == 0 && !strcmp(net_addr_text(host_addr(server.h, on_server), text, sizeof text), "10.0.4.1:1000"));

    /* The client's router gives it a new address: after one question and its answer the server follows */
    net_sim_move(host_socket(a.h), "10.0.4.200:2345");
    for (u32 i = 40; i < 60; i++) { CHECK(!say(&a, a.conn, 1, i, 300)); CHECK(!say(&server, on_server, 1, i, 300)); run(50); }
    run(500);
    host_get_stats(server.h, on_server, &st);
    CHECK(server.in[1] == 60 && a.in[1] == 60 && st.moved == 1 && !strcmp(net_addr_text(host_addr(server.h, on_server), text, sizeof text), "10.0.4.200:2345"));
    CHECK(!server.broken && !a.broken && server.disconnected == 0 && a.disconnected == 0);
    net_sim_tap(g_world, 0, 0);
    end(&server); end(&a);
    net_sim_destroy(g_world);
}

/* --- finding servers --- */

static int g_flip;
static int flip(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len) {
    (void)ctx; (void)from; (void)to;
    if ((data[0] & 15) == SEC_PKT_INFO) { CHECK(*len == HOST_INFO_SIZE); if (g_flip) data[g_flip] ^= 1; }
    return 1;
}

static void test_lan(void) {
    static peer alpha, beta, other, c;
    world(5, 3);
    host_config ac = config(&alpha, 1, "192.168.1.10:7777", 1), bc = config(&beta, 2, "192.168.1.11:7777", 1), oc = config(&other, 3, "192.168.1.12:7777", 1);
    ac.name = "Alpha"; ac.password = "secret"; ac.max_conns = 16;
    bc.name = "Beta\x1b[31m";                                          /* a name that would paint the server list red */
    oc.name = "Other content"; oc.app_hash[0] ^= 1; oc.max_conns = 64;
    start(&alpha, &ac); start(&beta, &bc); start(&other, &oc);
    client(&c, 9, "192.168.1.50:5000");
    net_sim_tap(g_world, flip, 0);
    host_discover(c.h, PORT);
    run(100);
    CHECK(c.found == 3);
    int seen = 0;
    for (int i = 0; i < 3 && i < c.found; i++) {
        const host_info *const f = &c.info[i];
        char text[64];
        net_addr_text(&f->addr, text, sizeof text);
        if (!memcmp(f->key, alpha.id.pk, SEC_KEY)) { seen |= 1; CHECK(!strcmp(f->name, "Alpha") && f->password && f->slots == 16 && f->players == 0 && f->same_content && f->version == SEC_VERSION && !strcmp(text, "192.168.1.10:7777") && f->ping_ms > 5 && f->ping_ms < 20); }
        if (!memcmp(f->key, beta.id.pk, SEC_KEY)) { seen |= 2; CHECK(!strcmp(f->name, "") && !f->password && f->slots == 128 && f->same_content); }
        if (!memcmp(f->key, other.id.pk, SEC_KEY)) { seen |= 4; CHECK(!strcmp(f->name, "Other content") && !f->same_content && f->slots == 64); }
    }
    CHECK(seen == 7);
    /* One server asked directly, with somebody connected to it */
    c.conn = host_connect(c.h, "192.168.1.11:7777", 0, 0, 0);
    run(300);
    c.found = 0;
    net_addr to;
    net_addr_parse(&to, "192.168.1.11:7777", 0);
    host_query(c.h, &to);
    run(100);
    CHECK(c.connected == 1 && c.found == 1 && c.info[0].players == 1 && !memcmp(c.info[0].key, beta.id.pk, SEC_KEY));
    /* An answer changed on the way is not shown, whichever byte it is */
    c.found = 0;
    for (g_flip = 1; g_flip < HOST_INFO_SIZE; g_flip += 3) { host_query(c.h, &to); run(20); }
    g_flip = 0;
    CHECK(c.found == 0);
    /* Neither is an answer nobody asked for, or a question that is too short to be answered */
    {
        u8 pkt[HOST_QUERY_SIZE] = { SEC_PKT_QUERY, 'A', 'S', 'R', 'V', 1, 2, 3, 4, 5, 6, 7, 8 }, got[NET_MAX_PACKET];
        net_addr from;
        net_socket *const raw = net_sim_open(g_world, "192.168.1.77:7", 0, 0);
        net_send(raw, &to, pkt, sizeof pkt);
        run(20);
        const int len = net_recv(raw, &from, got, sizeof got, 0);
        CHECK(len == HOST_INFO_SIZE && !memcmp(got + 1, pkt + 5, 8));
        net_addr_parse(&to, "192.168.1.50:5000", 0);
        net_send(raw, &to, got, len);                                  /* a genuine answer, but to somebody else's question */
        net_addr_parse(&to, "192.168.1.11:7777", 0);
        net_send(raw, &to, pkt, sizeof pkt - 1);
        net_send(raw, &to, pkt, 100);
        pkt[2] = 'X';
        net_send(raw, &to, pkt, sizeof pkt);
        run(50);
        CHECK(c.found == 0 && net_recv(raw, &from, got, sizeof got, 0) == 0);
        net_close(raw);
    }
    net_sim_tap(g_world, 0, 0);
    end(&alpha); end(&beta); end(&other); end(&c);
    net_sim_destroy(g_world);
}

/* --- a full server --- */

static void test_128(void) {
    enum { N = 128, SECONDS = 6, STEP = 4 };
    static peer server, c[N];
    host_stats st;
    const net_link l = { .delay_ms = 30, .jitter_ms = 10, .loss = 0.02f, .duplicate = 0.01f, .reorder = 0.02f, .reorder_ms = 20 };
    g_world = net_sim_create(6);
    net_sim_link(g_world, &l);
    g_peer_count = 0;
    const host_config sc = config(&server, 1, "10.0.0.1:7777", 1);
    start(&server, &sc);
    for (u32 i = 0; i < N; i++) {
        char addr[32];
        snprintf(addr, sizeof addr, "10.1.%u.%u:%u", i / 200, 1 + i % 200, 2000 + i);
        client(&c[i], 100 + i, addr);
        c[i].conn = host_connect(c[i].h, "10.0.0.1:7777", 0, 0, 0);
    }
    run_by(2000, STEP);
    int up = 0;
    for (int i = 0; i < N; i++) up += c[i].connected;
    CHECK(up == N && host_count(server.h) == N && server.connected == N);
    /* Each client 31 small messages a second and an order every second; the server 21 states a second to each and news every second */
    u32 states = 0, inputs = 0;
    float in_low = 1e9f, in_high = 0;
    i64 gap = 0;
    for (u32 slot = 0; slot < SLOTS; slot++) host_gap_reset(server.h, server.conns[slot]);
    for (int ms = 0; ms < SECONDS * 1000; ms += STEP) {
        for (u32 i = 0; i < N; i++) {
            if (ms % 32 == (int)(i % 8) * 4) { CHECK(!say(&c[i], c[i].conn, CHAN_UNRELIABLE, 0, 40)); inputs++; }
            if (ms % 1000 == (int)(i % 250) * 4) CHECK(!say(&c[i], c[i].conn, 1, (u32)(ms / 1000), 200));
        }
        for (u32 slot = 0; slot < SLOTS; slot++) {
            if (!server.conns[slot]) continue;
            if (ms % 48 == 0) { CHECK(!say(&server, server.conns[slot], CHAN_UNRELIABLE, 1 + states, 120)); states++; }
            if (ms % 1000 == 500) CHECK(!say(&server, server.conns[slot], 0, (u32)(ms / 1000), 400));
        }
        run_by(STEP, STEP);
    }
    for (u32 slot = 0; slot < SLOTS; slot++) if (server.conns[slot] && !host_get_stats(server.h, server.conns[slot], &st)) {
        in_low = minf(in_low, st.rx_packets_s); in_high = maxf(in_high, st.rx_packets_s);
        if (st.chan.gap_longest > gap) gap = st.chan.gap_longest;
    }
    run_by(1500, STEP);
    u32 got_states = 0, news = 0, broken = server.broken, gone = (u32)server.disconnected;
    for (int i = 0; i < N; i++) { got_states += c[i].in[CHAN_STREAMS]; news += c[i].in[0]; broken += c[i].broken; gone += (u32)c[i].disconnected; }
    CHECK(server.in[1] == N * SECONDS && news == N * SECONDS && broken == 0 && gone == 0 && host_count(server.h) == N);
    CHECK(server.in[CHAN_STREAMS] > inputs * 96 / 100 && server.in[CHAN_STREAMS] <= inputs && got_states > states * 96 / 100 && got_states <= states);
    CHECK(server.delivered + server.lost == states && server.delivered > states * 93 / 100 && server.delivered <= got_states);
    float rtt_low = 1e9f, rtt_high = 0, rtt_sum = 0;
    u64 malformed = 0, refused = 0, packets = 0;
    for (u32 slot = 0; slot < SLOTS; slot++) {
        if (!server.conns[slot] || host_get_stats(server.h, server.conns[slot], &st)) continue;
        rtt_low = minf(rtt_low, st.chan.rtt_ms); rtt_high = maxf(rtt_high, st.chan.rtt_ms); rtt_sum += st.chan.rtt_ms;
        malformed += st.chan.malformed; refused += st.refused; packets += st.chan.rx_packets + st.chan.tx_packets;
        CHECK(st.chan.rtt_min_ms >= 60 && st.chan.loss < 0.2f && server.loose[slot] > (u32)SECONDS * 31 * 85 / 100);
    }
    CHECK(rtt_low >= 60 && rtt_high < 110 && malformed == 0 && refused == 0 && in_low >= 25 && in_high < 45 && gap < 250000);
    printf("test_net_host: 128 clients, 2%% loss: %u of %u states and %u of %u inputs arrived, round trip %.0f..%.0f ms (mean %.0f), %.0f..%.0f packets/s from each, longest silence %.0f ms, %llu packets\n",
           got_states, states, server.in[CHAN_STREAMS], inputs, (double)rtt_low, (double)rtt_high, (double)rtt_sum / N, (double)in_low, (double)in_high, (double)gap * 1e-3, (unsigned long long)packets);
    end(&server);
    for (int i = 0; i < N; i++) end(&c[i]);
    net_sim_destroy(g_world);
}

/* --- the real thing: UDP on this machine --- */

static int pump(peer **list, int n, int ms, const int *until, int value) {
    for (int t = 0; t < ms; t++) {
        for (int i = 0; i < n; i++) { host_update(list[i]->h); drain(list[i]); }
        if (until && *until == value) return t;
        usleep(1000);
    }
    return ms;
}

static void test_loopback(void) {
    static peer server, a, b, wrong;
    peer *all[4] = { &server, &a, &b, &wrong };
    char where[64];
    host_stats st;
    host_config sc = config(&server, 1, 0, 1);
    sc.sim = 0; sc.password = "over the wire"; sc.name = "Loopback";
    server.h = host_create(&sc);
    if (!server.h) { printf("test_net_host: no sockets here, the part over real UDP is skipped\n"); return; }
    server.next = calloc(SLOTS, sizeof *server.next); server.loose = calloc(SLOTS, sizeof *server.loose);
    const u16 port = net_port(host_socket(server.h));
    for (int i = 1; i < 4; i++) {
        host_config cc = config(all[i], 40 + (u32)i, 0, 0);
        cc.sim = 0;
        all[i]->h = host_create(&cc);
        CHECK(all[i]->h != 0);
        if (!all[i]->h) exit(1);
        all[i]->next = calloc(SLOTS, sizeof *all[i]->next); all[i]->loose = calloc(SLOTS, sizeof *all[i]->loose);
    }
    snprintf(where, sizeof where, "127.0.0.1:%u", port);
    a.conn = host_connect(a.h, where, 0, "over the wire", 0);          /* the password is worked on by another thread meanwhile */
    wrong.conn = host_connect(wrong.h, where, 0, "over the wife", 0);
    b.conn = host_connect(b.h, "localhost", port, "over the wire", 0); /* by name: both families, whichever answers */
    pump(all, 4, 8000, &a.connected, 1);
    pump(all, 4, 8000, &wrong.disconnected, 1);
    CHECK(a.connected == 1 && wrong.connected == 0 && wrong.reason == NET_PASSWORD && wrong.by_peer);
    pump(all, 4, 8000, &b.connected, 1);
    if (b.reason == NET_LOOKUP) printf("test_net_host: no name service here, connecting by name is skipped\n");
    else CHECK(b.connected == 1);
    const host_conn a_on_server = server.conns[0] && !memcmp(host_key(server.h, server.conns[0]), a.id.pk, SEC_KEY) ? server.conns[0] : 0;
    host_conn found = a_on_server;
    for (u32 slot = 0; slot < SLOTS && !found; slot++) if (server.conns[slot] && !memcmp(host_key(server.h, server.conns[slot]), a.id.pk, SEC_KEY)) found = server.conns[slot];
    CHECK(found != 0);
    for (u32 i = 0; i < 50; i++) { CHECK(!say(&a, a.conn, 0, i, 500)); CHECK(!say(&server, found, 1, i, 500)); CHECK(!say(&a, a.conn, CHAN_UNRELIABLE, 1 + i, 100)); host_flush(a.h); }
    CHECK(!say(&server, found, 3, 0, 2 << 20));
    const int took = pump(all, 4, 8000, (const int *)&a.big_len, 2 << 20);
    if (getenv("NET_PRINT")) { host_get_stats(server.h, found, &st); printf("loopback: big %u progress %u cwnd %u flight %u lost %llu acked %llu tx %llu rtt %.2f min %.2f refused %llu queued %u\n", a.big_len, a.progress, st.chan.cwnd, st.chan.in_flight, (unsigned long long)st.chan.tx_lost, (unsigned long long)st.chan.tx_acked, (unsigned long long)st.chan.tx_packets, (double)st.chan.rtt_ms, (double)st.chan.rtt_min_ms, (unsigned long long)st.refused, st.chan.queued[3]); }
    pump(all, 4, 1200, 0, 0);
    CHECK(server.in[0] == 50 && a.in[1] == 50 && a.big_len == 2 << 20 && !a.broken && !server.broken && server.in[CHAN_STREAMS] == 50 && a.delivered == 50);
    CHECK(!host_get_stats(server.h, found, &st) && st.chan.rtt_ms > 0 && st.chan.rtt_ms < 50 && st.chan.malformed == 0 && st.chan.forged == 0 && st.rx_packets_s > 0);
    printf("test_net_host: real UDP on port %u: joined with a password, 2 MB in %d ms, round trip %.2f ms\n", port, took, (double)st.chan.rtt_ms);
    /* Found from outside too */
    net_addr to;
    net_addr_parse(&to, where, 0);
    host_query(a.h, &to);
    pump(all, 4, 2000, &a.found, 1);
    CHECK(a.found == 1 && !strcmp(a.info[0].name, "Loopback") && a.info[0].password && a.info[0].players == (b.connected ? 2 : 1) && !memcmp(a.info[0].key, server.id.pk, SEC_KEY));
    host_kick(server.h, found, NET_KICKED, "enough");
    pump(all, 4, 2000, &a.disconnected, 1);
    CHECK(a.disconnected == 1 && a.reason == NET_KICKED && !strcmp(a.text, "enough"));
    host_destroy(server.h); server.h = 0;
    if (b.connected) { pump(all + 1, 3, 2000, &b.disconnected, 1); CHECK(b.disconnected == 1 && b.reason == NET_SHUTDOWN); }
    for (int i = 0; i < 4; i++) { host_destroy(all[i]->h); free(all[i]->next); free(all[i]->loose); free(all[i]->big); }
}

int main(void) {
    if (sec_init()) return 1;
    const clock_t t0 = clock();
    test_join();
    test_full_and_work();
    test_crowd();
    test_other_address();
    test_strangers();
    test_limits_and_moving();
    test_lan();
    test_128();
    test_loopback();
    printf("test_net_host: %.2f s, %s\n", (double)(clock() - t0) / CLOCKS_PER_SEC, g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
