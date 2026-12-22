#include "net/socket.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

static void test_addresses(void) {
    static const struct { const char *in, *out; int ok; } cases[] = {
        { "1.2.3.4", "1.2.3.4:27015", 1 }, { "1.2.3.4:80", "1.2.3.4:80", 1 }, { "::1", "[::1]:27015", 1 }, { "[::1]:9", "[::1]:9", 1 }, { "[2001:db8::7]", "[2001:db8::7]:27015", 1 },
        { "::ffff:10.0.0.1", "10.0.0.1:27015", 1 }, { "fe80::1%1", "[fe80::1%1]:27015", 1 }, { "[fe80::1%1]:5", "[fe80::1%1]:5", 1 }, { "0.0.0.0:0", "0.0.0.0:0", 1 },
        { "", 0, 0 }, { "example.org", 0, 0 }, { "1.2.3.4:", 0, 0 }, { "1.2.3.4:70000", 0, 0 }, { "1.2.3.4:8x", 0, 0 }, { "1.2.3.4:-1", 0, 0 }, { "[::1", 0, 0 }, { "[::1]x", 0, 0 },
        { "1.2.3", "1.2.3:27015", 0 }, { "256.1.1.1", 0, 0 }, { "::1::2", 0, 0 }, { "1.2.3.4%1", 0, 0 }, { ":::::::::::::::::::::::::::::::::::::::::::::::::", 0, 0 },
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        net_addr a;
        char text[80];
        const int ok = !net_addr_parse(&a, cases[i].in, 27015);
        CHECK(ok == cases[i].ok);
        if (ok && cases[i].ok) {
            CHECK(!strcmp(net_addr_text(&a, text, sizeof text), cases[i].out));
            net_addr again;
            CHECK(!net_addr_parse(&again, text, 1) && net_addr_same(&a, &again));
        }
    }
    char huge[600];
    memset(huge, '1', sizeof huge); huge[sizeof huge - 1] = 0;
    net_addr a, b;
    CHECK(net_addr_parse(&a, huge, 1) && net_addr_parse(&a, 0, 1));
    char tiny[4];
    net_addr_parse(&a, "[2001:db8::7]:1", 0);
    net_addr_text(&a, tiny, sizeof tiny);
    CHECK(strlen(tiny) == 3);
    /* What one customer owns */
    u8 ha[8], hb[8];
    net_addr_parse(&a, "10.1.2.3:5", 0); net_addr_parse(&b, "10.1.2.3:6", 0);
    CHECK(net_addr_is_v4(&a) && net_addr_host(&a, ha) == 4 && net_addr_host(&b, hb) == 4 && !memcmp(ha, hb, 8) && !net_addr_same(&a, &b));
    net_addr_parse(&a, "2001:db8:1:2::1", 0); net_addr_parse(&b, "2001:db8:1:2:ffff::9", 0);
    CHECK(!net_addr_is_v4(&a) && net_addr_host(&a, ha) == 8 && net_addr_host(&b, hb) == 8 && !memcmp(ha, hb, 8));
    net_addr_parse(&b, "2001:db8:1:3::1", 0); net_addr_host(&b, hb);
    CHECK(memcmp(ha, hb, 8));
}

static void test_lookup(void) {
    net_addr out[4];
    net_lookup *l = net_lookup_start("192.168.7.7:99", 5);
    CHECK(net_lookup_poll(l, out, 4) == 1 && out[0].port == 99);       /* a number needs no thread and no waiting */
    net_lookup_free(l);
    static const char *const bad[] = { "", "host name", "a:b:c", "name:99999", "name:", "/etc/passwd", ":5" };
    for (size_t i = 0; i < COUNT(bad); i++) { l = net_lookup_start(bad[i], 5); CHECK(net_lookup_poll(l, out, 4) == -1); net_lookup_free(l); }
    l = net_lookup_start(0, 5); CHECK(net_lookup_poll(l, out, 4) == -1); net_lookup_free(l);
    /* A name: the call returns at once whatever the resolver does */
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    l = net_lookup_start("localhost:4242", 5);
    net_lookup *const dropped = net_lookup_start("localhost", 5);
    net_lookup_free(dropped);                                             /* let go while it may still be running */
    clock_gettime(CLOCK_MONOTONIC, &t1);
    CHECK((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 < 50);
    int got = 0;
    for (int i = 0; i < 3000 && !(got = net_lookup_poll(l, out, 4)); i++) usleep(1000);
    if (got > 0) { char text[80]; CHECK(out[0].port == 4242); net_addr_text(&out[0], text, sizeof text); CHECK(!strncmp(text, "127.", 4) || !strncmp(text, "[::1]", 5)); }
    else printf("test_net_socket: no resolver here, name lookup not checked\n");
    net_lookup_free(l);
    usleep(20000);                                                        /* the dropped one cleans up after itself: the leak check would tell */
}

typedef struct seen { u64 hash; int count; i64 first, last; int order_breaks; u32 highest; } seen;
static void drain(net_socket *s, seen *n) {
    net_addr from;
    u8 buf[NET_MAX_PACKET];
    i64 when;
    for (int len; (len = net_recv(s, &from, buf, sizeof buf, &when));) {
        u32 id;
        memcpy(&id, buf, 4);
        n->hash = hash_bytes(buf, (size_t)len, n->hash) ^ (u64)when;
        if (!n->count++) n->first = when;
        n->last = when;
        if (id < n->highest) n->order_breaks++; else n->highest = id;
    }
}

static seen run_link(u64 seed, const net_link *l, int packets, int size, int ms) {
    net_sim *const w = net_sim_create(seed);
    net_socket *const a = net_sim_open(w, "10.0.0.1:1000", 0, 0), *const b = net_sim_open(w, "10.0.0.2:2000", 0, 0);
    net_addr to;
    net_addr_parse(&to, "10.0.0.2:2000", 0);
    net_sim_link(w, l);
    seen n = { 0 };
    u8 data[NET_MAX_PACKET] = { 0 };
    for (int i = 0; i < ms; i++) {
        if (i < packets) { const u32 id = (u32)i; memcpy(data, &id, 4); CHECK(!net_send(a, &to, data, size)); }
        net_sim_advance(w, 1000);
        drain(b, &n);
    }
    net_close(a); net_close(b);
    net_sim_destroy(w);
    return n;
}

static int g_tap_calls;
static int tap_edit(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len) {
    (void)ctx; (void)from; (void)to;
    g_tap_calls++;
    if (data[0] == 'd') return 0;
    if (data[0] == 'c') { data[1] = '!'; *len = 2; }
    return 1;
}
static int echo_filter(void *ctx, i64 now, const net_addr *from, const u8 *data, int len, u8 *reply) {
    (void)now; (void)from;
    ++*(int *)ctx;
    if (data[0] == 'p') return NET_PASS;
    if (data[0] == 'e') { memcpy(reply, data, (size_t)len); return len; }                      /* same size: allowed */
    if (data[0] == 'g') { memset(reply, 'G', (size_t)len + 1); return len + 1; }               /* one byte more: must not leave */
    return NET_DROP;
}

static void test_simulator(void) {
    const net_link clean = { .delay_ms = 20 };
    seen n = run_link(1, &clean, 100, 50, 300);
    CHECK(n.count == 100 && n.order_breaks == 0 && n.first == 1000000 + 20000 && n.last == 1000000 + 99000 + 20000);

    /* The same seed gives the same run, another seed another */
    const net_link rough = { .delay_ms = 150, .jitter_ms = 40, .loss = 0.1f, .duplicate = 0.05f, .reorder = 0.1f, .reorder_ms = 60 };
    const seen r1 = run_link(7, &rough, 4000, 200, 5000), r2 = run_link(7, &rough, 4000, 200, 5000), r3 = run_link(8, &rough, 4000, 200, 5000);
    CHECK(r1.hash == r2.hash && r1.count == r2.count && r1.hash != r3.hash);
    /* 4000 sent, 10% lost, 5% of the rest doubled: 3780 expected */
    CHECK(r1.count > 3650 && r1.count < 3900 && r1.order_breaks > 200 && r1.first >= 1000000 + 150000);

    /* A line of 50 kB/s carries that much and drops what queues too long */
    const net_link thin = { .delay_ms = 10, .bandwidth = 50000, .queue_ms = 100 };
    n = run_link(3, &thin, 2000, 500, 3000);                                                   /* offered: 500 kB/s for two seconds */
    const double rate = (double)n.count * 500 / ((double)(n.last - n.first) * 1e-6);
    CHECK(rate > 48000 && rate < 52000 && n.count > 180 && n.count < 230 && n.order_breaks == 0);

    net_sim *const w = net_sim_create(5);
    int filter_calls = 0;
    net_socket *const a = net_sim_open(w, "10.0.0.1:1000", 0, 0), *const b = net_sim_open(w, "[2001:db8::2]:2000", echo_filter, &filter_calls), *const c = net_sim_open(w, "10.0.0.3:2000", 0, 0);
    net_addr to_b, to_c, nowhere, all, from, ghost;
    u8 buf[NET_MAX_PACKET];
    net_addr_parse(&to_b, "[2001:db8::2]:2000", 0); net_addr_parse(&to_c, "10.0.0.3:2000", 0); net_addr_parse(&nowhere, "10.9.9.9:1", 0); net_addr_parse(&ghost, "6.6.6.6:666", 0);
    CHECK(net_simulated(a) && net_port(b) == 2000 && net_now(a) == net_sim_now(w));
    CHECK(net_send(a, &to_b, buf, 0) == -1 && net_send(a, &to_b, buf, NET_MAX_PACKET + 1) == -1);
    /* The filter passes, drops, answers, and can't answer with more than it got */
    net_send(a, &to_b, "pass", 4); net_send(a, &to_b, "x", 1); net_send(a, &to_b, "echo", 4); net_send(a, &to_b, "grow", 4); net_send(a, &nowhere, "lost", 4);
    net_sim_advance(w, 5000);
    CHECK(filter_calls == 4 && net_recv(b, &from, buf, sizeof buf, 0) == 4 && !memcmp(buf, "pass", 4) && net_recv(b, &from, buf, sizeof buf, 0) == 0);
    CHECK(net_recv(a, &from, buf, sizeof buf, 0) == 4 && !memcmp(buf, "echo", 4) && net_addr_same(&from, &to_b) && net_recv(a, &from, buf, sizeof buf, 0) == 0);
    net_stats st;
    net_get_stats(b, &st);
    CHECK(st.rx_packets == 4 && st.rx_filtered == 3 && st.replies == 1 && st.tx_packets == 1);
    net_sim_stats ws;
    net_sim_get_stats(w, &ws);
    CHECK(ws.no_route == 1 && ws.sent == 6);
    /* A forged sender arrives as written; the tap changes and drops */
    net_sim_inject(w, &ghost, &to_c, "boo", 3);
    net_sim_tap(w, tap_edit, 0);
    net_send(a, &to_c, "drop", 4); net_send(a, &to_c, "cut", 3); net_send(a, &to_c, "ok", 2);
    net_sim_advance(w, 1000);
    CHECK(net_recv(c, &from, buf, sizeof buf, 0) == 3 && net_addr_same(&from, &ghost));
    CHECK(net_recv(c, &from, buf, sizeof buf, 0) == 2 && !memcmp(buf, "c!", 2) && net_recv(c, &from, buf, sizeof buf, 0) == 2 && !memcmp(buf, "ok", 2) && !net_recv(c, &from, buf, sizeof buf, 0));
    CHECK(g_tap_calls == 3);
    net_sim_tap(w, 0, 0);
    /* A shout reaches everyone on that port but not the one who shouted */
    CHECK(net_lan_targets(c, &all, 1, 2000) == 1);
    net_send(c, &all, "pong?", 5);
    net_sim_advance(w, 1000);
    CHECK(net_recv(b, &from, buf, sizeof buf, 0) == 5 && net_addr_same(&from, &to_c) && !net_recv(c, &from, buf, sizeof buf, 0) && !net_recv(a, &from, buf, sizeof buf, 0));
    /* A buffer that is too small gets nothing, and nothing is written past it */
    net_send(a, &to_c, "four", 4);
    net_sim_advance(w, 1000);
    u8 small[3] = { 9, 9, 9 };
    CHECK(net_recv(c, &from, small, 2, 0) == 0 && small[0] == 9 && small[2] == 9);
    /* One link of its own */
    const net_link dead = { .loss = 1 };
    net_sim_link_of(a, &dead);
    net_send(a, &to_c, "gone", 4); net_send(c, &to_b, "pfine", 5);
    net_sim_advance(w, 1000);
    CHECK(!net_recv(c, &from, buf, sizeof buf, 0) && net_recv(b, &from, buf, sizeof buf, 0) == 5);
    net_send(a, &to_c, "left", 4);       /* still in the air when everything is torn down */
    net_close(a); net_close(b); net_close(c);
    net_sim_destroy(w);
}

static int wait_recv(net_socket *s, net_addr *from, u8 *buf, int cap, i64 *when) {
    for (int i = 0; i < 2000; i++) { const int len = net_recv(s, from, buf, cap, when); if (len) return len; usleep(500); }
    return 0;
}

static void test_loopback(void) {
    int filter_calls = 0;
    net_socket *const server = net_open(&(net_config){ .bind = "::1", .threaded = 1, .filter = echo_filter, .filter_ctx = &filter_calls, .queue = 64 });
    net_socket *client = server ? net_open(&(net_config){ .bind = "::1" }) : 0;
    net_socket *const server4 = net_open(&(net_config){ .threaded = 1 });
    net_socket *const client4 = server4 ? net_open(&(net_config){ .bind = "127.0.0.1" }) : 0;
    if (!server4 || !client4) { printf("test_net_socket: no UDP sockets here, loopback not checked\n"); net_close(server); net_close(client); net_close(server4); net_close(client4); return; }
    net_addr to, from;
    u8 buf[NET_MAX_PACKET], big[NET_MAX_PACKET];
    char text[80];
    i64 when = 0;
    /* IPv4 into the socket that listens on everything */
    snprintf(text, sizeof text, "127.0.0.1:%u", net_port(server4));
    CHECK(!net_addr_parse(&to, text, 0) && net_port(server4) && net_port(client4));
    for (size_t i = 0; i < sizeof big; i++) big[i] = (u8)(i * 7);
    const i64 before = net_now(client4);
    CHECK(!net_send(client4, &to, big, sizeof big) && !net_send(client4, &to, "hi", 2));
    CHECK(wait_recv(server4, &from, buf, sizeof buf, &when) == NET_MAX_PACKET && !memcmp(buf, big, sizeof big) && net_addr_is_v4(&from) && from.port == net_port(client4));
    CHECK(when >= before && when <= net_now(server4));
    CHECK(wait_recv(server4, &from, buf, sizeof buf, 0) == 2);
    CHECK(!net_send(server4, &from, "back", 4));
    net_flush(server4);
    CHECK(wait_recv(client4, &from, buf, sizeof buf, 0) == 4 && !memcmp(buf, "back", 4) && from.port == net_port(server4));
    /* A datagram longer than ours never comes out, whoever sends it */
    const int raw = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(net_port(server4)), .sin_addr = { htonl(INADDR_LOOPBACK) } };
    u8 huge[3000] = { 0 };
    CHECK(sendto(raw, huge, sizeof huge, 0, (struct sockaddr *)&sa, sizeof sa) == sizeof huge && sendto(raw, huge, NET_MAX_PACKET + 1, 0, (struct sockaddr *)&sa, sizeof sa) == NET_MAX_PACKET + 1);
    CHECK(sendto(raw, "tail", 4, 0, (struct sockaddr *)&sa, sizeof sa) == 4);
    close(raw);
    CHECK(wait_recv(server4, &from, buf, sizeof buf, 0) == 4 && !memcmp(buf, "tail", 4));
    net_stats st;
    net_get_stats(server4, &st);
    CHECK(st.rx_oversize == 2 && st.rx_packets == 3 && st.tx_packets == 1);
    /* Sending where nothing can go is counted, not fatal */
    net_addr six;
    net_addr_parse(&six, "[2001:db8::1]:9", 0);
    net_send(client4, &six, "v6 from a v4 socket", 19);
    net_get_stats(client4, &st);
    CHECK(st.tx_failed == 1);
    net_addr targets[16];
    CHECK(net_lan_targets(client4, targets, 16, 27015) >= 1 && targets[0].port == 27015);

    if (client) {
        /* IPv6, with the filter on the socket's thread, and more than its ring holds */
        snprintf(text, sizeof text, "[::1]:%u", net_port(server));
        net_addr_parse(&to, text, 0);
        net_send(client, &to, "echo", 4); net_send(client, &to, "grow", 4); net_send(client, &to, "x", 1);
        CHECK(wait_recv(client, &from, buf, sizeof buf, 0) == 4 && !memcmp(buf, "echo", 4) && !net_addr_is_v4(&from));
        for (int i = 0; i < 500; i++) net_send(client, &to, "pile", 4);
        usleep(100000);
        int got = 0;
        while (net_recv(server, &from, buf, sizeof buf, 0) == 4) got++;
        net_get_stats(server, &st);
        CHECK(got >= 64 && got <= 500 && st.rx_full + (u64)got + 3 == st.rx_packets && st.replies == 1 && st.rx_filtered == 3 && !net_recv(client, &from, buf, sizeof buf, 0));
        /* The ring towards the thread fills up too: refused, not blocked */
        int refused = 0;
        for (int i = 0; i < 5000; i++) refused += net_send(server, &from, "flood", 5) != 0;
        net_flush(server);
        net_get_stats(server, &st);
        CHECK(refused == (int)st.tx_full);
    } else printf("test_net_socket: no IPv6 loopback here\n");
    net_close(server); net_close(client); net_close(server4); net_close(client4);
}

int main(void) {
    test_addresses();
    test_lookup();
    test_simulator();
    test_loopback();
    printf("test_net_socket: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
