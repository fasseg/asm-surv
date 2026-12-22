/* Two channels joined by the simulated network. Keys are fixed: the handshake has its own test. */
#include "net/bits.h"
#include "net/channel.h"
#include "net/socket.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

enum { TAGS = 4096 };
typedef struct end {
    chan *c;
    net_socket *sock;
    net_addr peer;
    u32 next[CHAN_STREAMS + 1], bytes[CHAN_STREAMS + 1], broken;   /* per stream; the last is for unreliable ones */
    u8 got[TAGS], verdict[TAGS];       /* unreliable messages by id: arrived here; what the sender was told (1 delivered, 2 lost) */
    u32 verdicts, double_verdicts, progress_calls, progress_last, progress_total, progress_broken;
    u8 *kept; u32 kept_len;            /* the last big message, taken over from the channel */
    u64 response; int responses, challenges;
    i64 sent_at[4096], latency_max; u32 latency_count;   /* stream 0 messages carry their number: how long did each take */
    struct end *other;
} end;

static net_sim *g_world;
static end g_a, g_b;

static u8 pattern(u32 seed, u32 i) { return (u8)(hash_u32(seed * 2654435761u + i / 4) >> (i % 4 * 8)); }
static void fill(u8 *m, u32 stream, u32 number, u32 len) {
    if (len >= 8) { memcpy(m, &number, 4); memcpy(m + 4, &len, 4); }
    for (u32 i = len >= 8 ? 8 : 0; i < len; i++) m[i] = pattern(number * 8 + stream, i);
}

static int on_message(void *ctx, int stream, u8 *data, u32 len, int heap) {
    end *const e = ctx;
    const u32 s = stream == CHAN_UNRELIABLE ? CHAN_STREAMS : (u32)stream;
    u32 number = 0, said = 0;
    if (len >= 8) { memcpy(&number, data, 4); memcpy(&said, data + 4, 4); }
    if (stream == CHAN_UNRELIABLE) { if (len >= 8 && number < TAGS) e->got[number]++; e->next[s]++; return 0; }
    /* Reliable: every message once, in order, whole */
    if (len >= 8) {
        if (number != e->next[s] || said != len) e->broken++;
        for (u32 i = 8; i < len; i += len > 100000 ? 97 : 1) if (data[i] != pattern(number * 8 + (u32)stream, i)) { e->broken++; break; }
        if (stream == 0 && number < 4096 && e->other->sent_at[number]) {
            const i64 took = net_sim_now(g_world) - e->other->sent_at[number];
            if (took > e->latency_max) e->latency_max = took;
            e->latency_count++;
        }
    }
    e->next[s]++; e->bytes[s] += len;
    if (heap && len > 100000) { free(e->kept); e->kept = data; e->kept_len = len; return 1; }
    return 0;
}
static void on_verdict(void *ctx, u32 tag, int delivered) {
    end *const e = ctx;
    if (tag >= TAGS) { e->broken++; return; }
    if (e->verdict[tag]) e->double_verdicts++;
    e->verdict[tag] = delivered ? 1 : 2;
    e->verdicts++;
}
static void on_progress(void *ctx, int stream, u32 have, u32 total) {
    end *const e = ctx;
    if (stream != 3 && total > 100000) e->progress_broken++;
    if (stream != 3) { e->progress_calls++; return; }
    if (have > total || (have <= e->progress_last && e->progress_last < e->progress_total)) e->progress_broken++;
    e->progress_calls++; e->progress_last = have; e->progress_total = total;
}
static void on_path(void *ctx, int response, u64 token) { end *const e = ctx; if (response) { e->response = token; e->responses++; } else e->challenges++; }

static void secrets(u8 c2s[64], u8 s2c[64]) { for (int i = 0; i < 64; i++) { c2s[i] = (u8)(i * 3 + 1); s2c[i] = (u8)(i * 5 + 2); } }

static void start(const chan_config *cfg_a, const chan_config *cfg_b, const net_link *link, u64 seed) {
    u8 c2s[64], s2c[64];
    sec_session sa, sb;
    chan_config ca, cb;
    secrets(c2s, s2c);
    sec_session_start(&sa, 0, c2s, s2c, 0xb0b);
    sec_session_start(&sb, 1, c2s, s2c, 0xa11ce);
    memset(&g_a, 0, sizeof g_a); memset(&g_b, 0, sizeof g_b);
    g_world = net_sim_create(seed);
    net_sim_link(g_world, link);
    g_a.sock = net_sim_open(g_world, "10.0.0.1:1", 0, 0); g_b.sock = net_sim_open(g_world, "10.0.0.2:2", 0, 0);
    net_addr_parse(&g_a.peer, "10.0.0.2:2", 0); net_addr_parse(&g_b.peer, "10.0.0.1:1", 0);
    g_a.other = &g_b; g_b.other = &g_a;
    if (cfg_a) ca = *cfg_a; else chan_defaults(&ca);
    if (cfg_b) cb = *cfg_b; else chan_defaults(&cb);
    ca.hooks = (chan_hooks){ &g_a, on_message, on_verdict, on_progress, on_path };
    cb.hooks = (chan_hooks){ &g_b, on_message, on_verdict, on_progress, on_path };
    g_a.c = chan_create(&ca, &sa, net_sim_now(g_world));
    g_b.c = chan_create(&cb, &sb, net_sim_now(g_world));
}
static void stop(void) {
    chan_destroy(g_a.c); chan_destroy(g_b.c);
    free(g_a.kept); free(g_b.kept);
    net_close(g_a.sock); net_close(g_b.sock);
    net_sim_destroy(g_world);
}

static void flush(end *e) {
    u8 pkt[NET_MAX_PACKET];
    for (int len, k = 0; k < 400 && (len = chan_pack(e->c, net_now(e->sock), pkt)); k++) { CHECK(len <= NET_MAX_PACKET); net_send(e->sock, &e->peer, pkt, len); }
}
static void run(int ms) {
    u8 pkt[NET_MAX_PACKET];
    net_addr from;
    i64 when;
    for (int t = 0; t < ms; t++) {
        for (end *e = &g_a; e; e = e == &g_a ? &g_b : 0) {
            for (int len; (len = net_recv(e->sock, &from, pkt, sizeof pkt, &when));) { chan_receive(e->c, when, pkt, len); if (chan_ack_due(e->c)) flush(e); }
            flush(e);
        }
        net_sim_advance(g_world, 1000);
    }
}
static int send_numbered(end *e, int stream, u32 number, u32 len) {
    u8 *const m = malloc(len + 1);
    fill(m, (u32)stream, number, len);
    if (stream == 0 && number < 4096) e->sent_at[number] = net_sim_now(g_world);
    const int r = stream == CHAN_UNRELIABLE ? chan_send_unreliable(e->c, m, len, number) : chan_send(e->c, stream, m, len);
    free(m);
    return r;
}

static const net_link perfect = { .delay_ms = 5 };
static const net_link rough = { .delay_ms = 150, .jitter_ms = 30, .loss = 0.10f, .duplicate = 0.05f, .reorder = 0.10f, .reorder_ms = 80 };

static void test_basics(void) {
    chan_stats st;
    start(0, 0, &perfect, 1);
    /* What one small unreliable message costs on the wire */
    u8 pkt[NET_MAX_PACKET];
    CHECK(!send_numbered(&g_a, CHAN_UNRELIABLE, 1, 100));
    const int first = chan_pack(g_a.c, net_now(g_a.sock), pkt);
    CHECK(first == 100 + SEC_OVERHEAD + 3 + 1 + 2);                             /* nothing to acknowledge yet: a short header, the first "answer at once", type and length */
    net_send(g_a.sock, &g_a.peer, pkt, first);
    run(100);
    CHECK(g_b.got[1] == 1 && g_a.verdict[1] == 1);
    CHECK(!send_numbered(&g_b, CHAN_UNRELIABLE, 9, 100));              /* in a running game there is always something fresh to acknowledge */
    run(8);
    CHECK(!send_numbered(&g_a, CHAN_UNRELIABLE, 2, 100));
    const int later = chan_pack(g_a.c, net_now(g_a.sock), pkt);
    CHECK(later == 100 + SEC_OVERHEAD + CHAN_HEADER + 2);
    printf("test_net_channel: a 100 byte message travels in %d bytes: %d protection, %d acknowledgement and token, 2 framing\n", later, SEC_OVERHEAD, CHAN_HEADER);
    net_send(g_a.sock, &g_a.peer, pkt, later);
    /* Sizes at the edges */
    CHECK(!send_numbered(&g_a, CHAN_UNRELIABLE, 3, CHAN_MAX_UNRELIABLE) && send_numbered(&g_a, CHAN_UNRELIABLE, 4, CHAN_MAX_UNRELIABLE + 1) == -1);
    CHECK(!send_numbered(&g_a, CHAN_UNRELIABLE, 5, 0));
    CHECK(!send_numbered(&g_b, 0, 0, 8) && !send_numbered(&g_b, 0, 1, CHAN_FRAGMENT) && !send_numbered(&g_b, 0, 2, CHAN_FRAGMENT + 1) && !send_numbered(&g_b, 0, 3, 60000));
    CHECK(!chan_send(g_b.c, 1, "", 0) && !chan_send(g_b.c, 2, "chat", 4));
    CHECK(chan_send(g_b.c, 4, "x", 1) == -1 && chan_send(g_b.c, -1, "x", 1) == -1 && chan_send(g_b.c, 2, pkt, (300 << 10)) == -1);
    run(300);
    CHECK(g_b.got[2] == 1 && g_b.got[3] == 1 && g_b.next[CHAN_STREAMS] == 4 && !g_b.broken && g_a.got[9] == 1);
    CHECK(g_a.next[0] == 4 && g_a.next[1] == 1 && g_a.next[2] == 1 && g_a.bytes[0] == 8 + CHAN_FRAGMENT * 2 + 1 + 60000 && !g_a.broken && g_a.progress_calls > 50 && !g_a.progress_broken);
    /* A quiet connection stays up and knows its round trip: 5 ms each way, measured in steps of 1 ms */
    run(20000);
    chan_get_stats(g_a.c, &st);
    if (getenv("NET_PRINT")) printf("rtt %f min %f raw %f loss %f mal %llu forged %llu\n", st.rtt_ms, st.rtt_min_ms, st.rtt_raw_ms, st.loss, (unsigned long long)st.malformed, (unsigned long long)st.forged);
    CHECK(chan_state(g_a.c) == CHAN_OPEN && chan_state(g_b.c) == CHAN_OPEN && st.rtt_ms >= 9 && st.rtt_ms <= 13 && st.rtt_min_ms >= 9 && st.rtt_raw_ms >= st.rtt_ms && st.loss == 0 && !st.malformed && !st.forged);
    CHECK(st.tx_lost == 0 && st.messages_out == 4 && st.messages_in == 7 && st.in_flight == 0 && chan_budget(g_a.c) >= 4 * 1200);
    /* Somebody else's packets and noise don't count */
    u8 noise[200] = { SEC_PKT_DATA, 0, 0, 0, 0, 0, 0, 1 };                     /* a packet number not seen before */
    CHECK(chan_receive(g_a.c, net_now(g_a.sock), noise, sizeof noise) == -1 && chan_receive(g_a.c, net_now(g_a.sock), noise, 3) == -1);
    chan_get_stats(g_a.c, &st);
    CHECK(st.forged == 1);
    /* Goodbye with a reason, even when control characters were asked for */
    chan_close(g_a.c, net_now(g_a.sock), NET_KICKED, "afk too long");
    CHECK(chan_state(g_a.c) == CHAN_CLOSING && chan_send(g_a.c, 0, "x", 1) == -1);
    run(300);
    const char *text = 0;
    int by_peer = 0;
    CHECK(chan_state(g_b.c) == CHAN_CLOSED && chan_reason(g_b.c, &text, &by_peer) == NET_KICKED && !strcmp(text, "afk too long") && by_peer);
    CHECK(chan_state(g_a.c) == CHAN_CLOSED && chan_reason(g_a.c, &text, &by_peer) == NET_KICKED && !by_peer);
    chan_get_stats(g_a.c, &st);
    const u64 sent = st.tx_packets;
    run(3000);
    chan_get_stats(g_a.c, &st);
    CHECK(st.tx_packets == sent && chan_pack(g_b.c, net_now(g_b.sock), pkt) == 0 && chan_receive(g_b.c, net_now(g_b.sock), pkt, 30) == -1);
    stop();

    start(0, 0, &perfect, 2);
    run(50);
    chan_close(g_b.c, net_now(g_b.sock), NET_SHUTDOWN, "bye\x1b[2J");
    run(300);
    CHECK(chan_state(g_a.c) == CHAN_CLOSED && chan_reason(g_a.c, &text, 0) == NET_SHUTDOWN && !strcmp(text, ""));
    stop();
}

static void test_verdicts(void) {
    const net_link lossy = { .delay_ms = 40, .jitter_ms = 20, .loss = 0.3f, .duplicate = 0.1f };
    start(0, 0, &lossy, 3);
    for (u32 i = 1; i <= 2000; i++) {
        CHECK(!send_numbered(&g_a, CHAN_UNRELIABLE, i, 20 + i % 300));
        if (i % 3 == 0) CHECK(!send_numbered(&g_a, CHAN_UNRELIABLE, 2000 + i / 3, 40));   /* several in one packet */
        run(i % 5 == 0 ? 20 : 3);
    }
    run(3000);
    u32 delivered = 0, lost = 0, wrong = 0, false_lost = 0, arrived = 0;
    for (u32 i = 1; i <= 2666; i++) {
        CHECK(g_a.verdict[i] && g_b.got[i] <= 1);                    /* everyone gets an answer; a duplicate on the wire is no second message */
        if (g_a.verdict[i] == 1) { delivered++; wrong += !g_b.got[i]; } else { lost++; false_lost += g_b.got[i]; }
        arrived += g_b.got[i];
    }
    /* "Delivered" is never said of something that did not arrive. "Lost" errs on the safe side, rarely */
    CHECK(wrong == 0 && g_a.double_verdicts == 0 && g_a.verdicts == 2666 && delivered > 1500 && lost > 500 && false_lost < arrived / 10);
    chan_stats st;
    chan_get_stats(g_a.c, &st);
    if (getenv("NET_PRINT")) printf("verdicts: loss %f rtt %f min %f raw %f var %f\n", (double)st.loss, (double)st.rtt_ms, (double)st.rtt_min_ms, (double)st.rtt_raw_ms, (double)st.rtt_var_ms);
    CHECK(st.loss > 0.15f && st.loss < 0.5f && st.rtt_ms > 79 && st.rtt_ms < 130);
    printf("test_net_channel: 30%% loss: %u delivered, %u lost of which %u had arrived after all; loss estimate %.2f\n", delivered, lost, false_lost, (double)st.loss);
    stop();
}

/* Every stream in both directions over a bad line, while a big message is on its way */
static void test_rough(void) {
    chan_config cfg;
    chan_defaults(&cfg);
    cfg.max_message[3] = 8 << 20;
    cfg.rekey_time = 500000;                                          /* and the keys move on every two seconds meanwhile */
    start(&cfg, &cfg, &rough, 4);
    enum { BIG = 3 << 20, ROUNDS = 400 };
    u8 *const big = malloc(BIG);
    fill(big, 3, 0, BIG);
    CHECK(!chan_send_owned(g_a.c, 3, big, BIG));
    rng r = rng_seed(77);
    u32 sent_a[3] = { 0 }, sent_b[3] = { 0 };
    for (int round = 0; round < ROUNDS; round++) {
        for (int s = 0; s < 3; s++) {
            const u32 len = s == 2 ? 8 + rng_below(&r, 200) : rng_below(&r, 10) ? 8 + rng_below(&r, 300) : 8 + rng_below(&r, 5000);
            CHECK(!send_numbered(&g_a, s, sent_a[s]++, len));
            if (round % 2) CHECK(!send_numbered(&g_b, s, sent_b[s]++, len / 2 + 8));
        }
        run(50);
    }
    int ms = ROUNDS * 50;
    u32 done = 0, total = 0;
    CHECK(chan_sending(g_a.c, 3, &done, &total) == 1 && total == BIG && done > 0 && done < BIG);
    for (; ms < 600000 && (g_b.next[3] < 1 || g_b.next[0] < sent_a[0] || g_a.next[1] < sent_b[1]); ms += 100) run(100);
    run(2000);
    for (int s = 0; s < 3; s++) CHECK(g_b.next[s] == sent_a[s] && g_a.next[s] == sent_b[s]);
    CHECK(g_b.next[3] == 1 && g_b.kept_len == BIG && !g_a.broken && !g_b.broken && !g_b.progress_broken && g_b.progress_last == BIG && !chan_sending(g_a.c, 3, 0, 0));
    u8 *const again = malloc(BIG);
    fill(again, 3, 0, BIG);
    CHECK(g_b.kept && !memcmp(again, g_b.kept, BIG));
    free(again);
    /* Small messages were not stuck behind the big one: a few round trips at most, on a line that loses every tenth packet */
    CHECK(g_b.latency_count == sent_a[0] && g_b.latency_max < 4000000);
    chan_stats a, b;
    chan_get_stats(g_a.c, &a); chan_get_stats(g_b.c, &b);
    CHECK(!a.malformed && !b.malformed && !a.forged && !b.forged && b.replayed > 100 && a.resent > 200 && chan_session(g_a.c)->rekeys > 20 && chan_session(g_b.c)->tx_gen > 20);
    CHECK(a.queued[0] == 0 && a.queued[3] == 0 && a.in_flight < 3000 && a.rtt_ms > 300 && a.rtt_ms < 480 && a.loss > 0.05f);
    printf("test_net_channel: 10%% loss, 150 ms, reordering, duplicates: 3 MB and %u messages in %d s of line time; slowest small message %.0f ms; %llu of %llu packets lost, %llu fragments sent again\n",
           sent_a[0] + sent_a[1] + sent_a[2] + sent_b[0] + sent_b[1] + sent_b[2], ms / 1000, (double)g_b.latency_max * 1e-3, (unsigned long long)a.tx_lost, (unsigned long long)a.tx_packets, (unsigned long long)a.resent);
    stop();
}

/* The size a joining player's world may have, over a good line */
static void test_large(void) {
    chan_config cfg;
    chan_defaults(&cfg);
    cfg.max_message[3] = CHAN_MAX_MESSAGE;
    const net_link fast = { .delay_ms = 1 };
    start(&cfg, &cfg, &fast, 5);
    enum { BIG = 64 << 20 };
    u8 *const big = malloc(BIG);
    fill(big, 3, 0, BIG);
    const u64 sum = hash_bytes(big, BIG, 1);
    CHECK(!chan_send_owned(g_a.c, 3, big, BIG));
    u8 *const second = malloc(CHAN_MAX_MESSAGE + 1);
    CHECK(chan_send_owned(g_a.c, 3, second, CHAN_MAX_MESSAGE + 1) == -1);     /* over the limit: refused, and the block is freed all the same */
    int ms = 0;
    for (; ms < 120000 && !g_b.kept; ms += 10) run(10);
    CHECK(g_b.kept_len == BIG && g_b.kept && hash_bytes(g_b.kept, BIG, 1) == sum && !g_b.progress_broken && g_b.progress_calls > 50000);
    chan_stats st;
    chan_get_stats(g_a.c, &st);
    CHECK(st.tx_lost == 0 && st.resent == 0 && st.cwnd >= 100 * 1200);
    printf("test_net_channel: 64 MB in %.1f s of line time over a clean line (%.1f MB/s, window %u kB)\n", ms * 1e-3, 64.0 / (ms * 1e-3), st.cwnd / 1000);
    stop();
}

/* --- a peer that holds the right keys and breaks every rule --- */

static sec_session g_rogue;
static void rogue_send(const u8 *plain, size_t n) {
    u8 pkt[NET_MAX_PACKET];
    const int len = sec_seal(&g_rogue, plain, (int)n, pkt, 0);
    CHECK(chan_receive(g_b.c, net_now(g_b.sock), pkt, len) == 0);    /* genuine as far as the keys go */
}
static bitio frame_start(u8 *buf, size_t cap) {
    bitio b = bits_writer(buf, cap);
    u32 zero = 0;
    bits_uint(&b, &zero, 0, 255); bits_uint(&b, &zero, 0, 65535);    /* no acknowledgement, token 0 */
    return b;
}
static void fragment(u32 type, u64 seq, u64 total, u64 len, u32 really) {
    u8 buf[SEC_MAX_PLAIN], data[CHAN_FRAGMENT + 64] = { 0 };
    bitio b = frame_start(buf, sizeof buf);
    bits_uint(&b, &type, 0, 255); bits_varint(&b, &seq);
    if (type & 8) bits_varint(&b, &total);
    bits_varint(&b, &len); bits_bytes(&b, data, really);
    CHECK(!b.bad);
    rogue_send(buf, bits_size(&b));
}

static void test_rogue(void) {
    u8 c2s[64], s2c[64];
    chan_stats st;
    chan_config cfg;
    chan_defaults(&cfg);
    cfg.max_message[1] = 5000;
    start(0, &cfg, &perfect, 6);
    secrets(c2s, s2c);
    sec_session_start(&g_rogue, 0, c2s, s2c, 0);                     /* the keys g_a has, used by hand */
    g_rogue.tx_pn = 1000;
    u64 expect = 0;
#define BROKEN(what) do { what; chan_get_stats(g_b.c, &st); CHECK(st.malformed == ++expect); } while (0)
#define FINE(what) do { what; chan_get_stats(g_b.c, &st); CHECK(st.malformed == expect); } while (0)
    FINE(fragment(0x10 | 4, 0, 0, 10, 10));                           /* a whole small message */
    CHECK(g_b.next[0] == 1);
    BROKEN(fragment(0x10 | 4, 1 + 64, 0, 10, 10));                    /* beyond the window */
    BROKEN(fragment(0x10 | 4, ~0ull, 0, 10, 10));
    BROKEN(fragment(0x10 | 3 | 4, 0, 0, 10, 10));                     /* a stream that takes nothing */
    BROKEN(fragment(0x10 | 4, 1, 0, 2000, 1100));                     /* longer than a fragment may be */
    BROKEN(fragment(0x10 | 4, 1, 0, 500, 100));                       /* claims more bytes than the packet has */
    BROKEN(fragment(0x10 | 1 | 8, 0, 5001, 1000, 1000));              /* a message larger than this stream takes */
    BROKEN(fragment(0x10 | 1 | 8, 1, 0xffffffffull, 1000, 1000));
    BROKEN(fragment(0x10 | 1 | 8, 1, 1ull << 40, 1000, 1000));
    BROKEN(fragment(0x10 | 1 | 8, 1, 1000, 1000, 1000));              /* "first of many" that is already everything */
    BROKEN(fragment(0x10 | 1 | 8 | 4, 2, 3000, 1000, 1000));          /* first and last at once */
    BROKEN(fragment(0x10 | 1, 3, 0, 100, 100));                       /* a middle without a beginning */
    FINE(fragment(0x10 | 1 | 8, 4, 3000, 1000, 1000));
    BROKEN(fragment(0x10 | 1 | 8, 5, 3000, 1000, 1000));              /* a second beginning inside a message */
    FINE(fragment(0x10 | 1 | 8, 6, 3000, 1000, 1000));
    BROKEN(fragment(0x10 | 1 | 4, 7, 0, 1000, 1000));                 /* ends too early */
    FINE(fragment(0x10 | 1 | 8, 8, 2000, 1000, 1000));
    BROKEN(fragment(0x10 | 1, 9, 0, 1000, 1000));                     /* full, but does not say "last" */
    FINE(fragment(0x10 | 1 | 8, 10, 2000, 1000, 1000));
    BROKEN(fragment(0x10 | 1 | 4, 11, 0, 1001, 1001));                /* runs over the announced size */
    CHECK(g_b.next[1] == 0);
    FINE(fragment(0x10 | 1 | 8, 12, 2000, 1000, 1000)); FINE(fragment(0x10 | 1 | 4, 13, 0, 1000, 1000));   /* and a proper one still gets through */
    CHECK(g_b.next[1] == 1);
    /* Out of order: held, each once; the same again is no error */
    FINE(fragment(0x10 | 4, 3, 0, 10, 10)); FINE(fragment(0x10 | 4, 3, 0, 10, 10)); FINE(fragment(0x10 | 4, 2, 0, 10, 10)); FINE(fragment(0x10 | 4, 0, 0, 10, 10));
    CHECK(g_b.next[0] == 1 && st.rx_duplicates == 2);
    FINE(fragment(0x10 | 4, 1, 0, 10, 10));
    CHECK(g_b.next[0] == 4);
    /* Frames nobody defined, frames cut short, an unreliable message with a lying length, text with control characters */
    u8 buf[64];
    bitio b;
    u32 v;
    u64 w;
    for (u32 type = 0; type < 256; type++) {
        if ((type >= 1 && type <= 6) || (type >= 0x10 && type < 0x20)) continue;
        b = frame_start(buf, sizeof buf); bits_uint(&b, &type, 0, 255);
        BROKEN(rogue_send(buf, bits_size(&b)));
    }
    b = frame_start(buf, sizeof buf); v = 3; bits_uint(&b, &v, 0, 255); v = 7; bits_uint(&b, &v, 0, 255);
    BROKEN(rogue_send(buf, bits_size(&b)));                           /* a path challenge with one byte of its eight */
    b = frame_start(buf, sizeof buf); v = 5; bits_uint(&b, &v, 0, 255); w = 1000; bits_varint(&b, &w);
    BROKEN(rogue_send(buf, bits_size(&b)));
    b = frame_start(buf, sizeof buf); v = 5; bits_uint(&b, &v, 0, 255); w = ~0ull; bits_varint(&b, &w);
    BROKEN(rogue_send(buf, bits_size(&b)));
    b = frame_start(buf, sizeof buf); v = 0x14; bits_uint(&b, &v, 0, 255); memset(buf + 4, 0xff, 20); b.at += 160;
    BROKEN(rogue_send(buf, bits_size(&b)));                           /* a number that never ends */
    BROKEN(rogue_send(buf, 0));
    b = frame_start(buf, sizeof buf); v = 2; bits_uint(&b, &v, 0, 255); v = NET_KICKED; bits_uint(&b, &v, 0, 255); v = 3; bits_uint(&b, &v, 0, 95); bits_bytes(&b, "a\nb", 3); bits_align(&b);
    BROKEN(rogue_send(buf, bits_size(&b)));
    CHECK(chan_state(g_b.c) == CHAN_OPEN);
    /* Acknowledging what was never sent, or without having seen it */
    b = bits_writer(buf, sizeof buf);
    v = 1; bits_uint(&b, &v, 0, 255); v = 0; bits_uint(&b, &v, 0, 65535); v = 4000000; bits_uint(&b, &v, 0, ~0u); v = 0; bits_uint(&b, &v, 0, 65535); v = ~0u; bits_uint(&b, &v, 0, ~0u);
    BROKEN(rogue_send(buf, bits_size(&b)));
    BROKEN(rogue_send(buf, 2));                                       /* half a header */
    /* After all that the channel is still in working order for honest use */
    CHECK(chan_state(g_b.c) == CHAN_OPEN && !send_numbered(&g_b, 0, 0, 500));
    u8 pkt[NET_MAX_PACKET];
    CHECK(chan_pack(g_b.c, net_now(g_b.sock), pkt) > 500);
    chan_malformed(g_b.c);
    chan_get_stats(g_b.c, &st);
    CHECK(st.malformed == expect + 1);
    stop();
}

/* A client that claims to be faster than it is, or slower */
static void test_liar(void) {
    u8 c2s[64], s2c[64], pkt[NET_MAX_PACKET], plain[NET_MAX_PACKET], buf[32];
    const net_link line = { .delay_ms = 50 };
    net_addr from;
    i64 when;
    chan_stats st;
    for (int mode = 0; mode < 3; mode++) {
        start(0, 0, &line, 7);
        secrets(c2s, s2c);
        sec_session_start(&g_rogue, 0, c2s, s2c, 0xb0b);
        u64 guesses = 0, next_guess = 0;
        for (int ms = 0; ms < 20000; ms++) {
            /* The server sends something 20 times a second */
            if (ms % 50 == 0) { chan_send_unreliable(g_b.c, "snapshot", 8, 0); flush(&g_b); }
            /* mode 0: honest timing but always claims the longest answering delay.
             * mode 1: also acknowledges packets before they arrive, guessing their number and the byte it can't know.
             * mode 2: honest but sits on every answer for 300 ms. */
            if (mode == 1 && ms % 50 == 1 && ms > 1000) {
                bitio b = bits_writer(buf, sizeof buf);
                u32 v = 1 | 127 << 1; bits_uint(&b, &v, 0, 255); v = 0; bits_uint(&b, &v, 0, 65535);
                v = (u32)next_guess; bits_uint(&b, &v, 0, ~0u); v = (u32)(guesses * 40503 & 65535); bits_uint(&b, &v, 0, 65535); v = 0; bits_uint(&b, &v, 0, ~0u);
                net_send(g_a.sock, &g_a.peer, pkt, sec_seal(&g_rogue, buf, (int)bits_size(&b), pkt, 0));
                guesses++;
            }
            for (int len; (len = net_recv(g_a.sock, &from, pkt, sizeof pkt, &when));) {
                u64 pn = 0;
                const int n = sec_open(&g_rogue, pkt, len, plain, &pn);
                if (n < 3) continue;
                next_guess = pn + 1;
                bitio b = bits_writer(buf, sizeof buf);
                u32 v = 1 | (mode == 2 ? 0u : 127u) << 1; bits_uint(&b, &v, 0, 255); v = 0; bits_uint(&b, &v, 0, 65535);
                v = (u32)pn; bits_uint(&b, &v, 0, ~0u); v = (u32)(plain[1] | plain[2] << 8); bits_uint(&b, &v, 0, 65535); v = 0; bits_uint(&b, &v, 0, ~0u);
                const int out = sec_seal(&g_rogue, buf, (int)bits_size(&b), pkt, 0);
                if (mode == 2) { const net_link slow = { .delay_ms = 350 }; net_sim_link_of(g_a.sock, &slow); }
                net_send(g_a.sock, &g_a.peer, pkt, out);
            }
            for (int len; (len = net_recv(g_b.sock, &from, pkt, sizeof pkt, &when));) chan_receive(g_b.c, when, pkt, len);
            net_sim_advance(g_world, 1000);
        }
        chan_get_stats(g_b.c, &st);
        /* The true round trip is 100 ms. Nothing makes it look shorter; lying about packets not yet seen is noticed. */
        if (mode == 0) CHECK(st.rtt_ms >= 99.9f && st.rtt_ms < 102 && st.rtt_min_ms >= 99.9f && st.malformed == 0);
        if (mode == 1) CHECK(st.rtt_ms >= 99.9f && st.rtt_min_ms >= 99.9f && st.malformed >= guesses - 1 && st.malformed <= guesses && guesses > 300);   /* the last try is still under way */
        if (mode == 2) CHECK(st.rtt_ms > 395 && st.rtt_ms < 410 && st.rtt_min_ms > 395);       /* slower: always possible, and visible */
        if (mode == 1) printf("test_net_channel: a client acknowledging packets early was caught %llu times in %llu tries; its round trip stayed %.0f ms\n", (unsigned long long)st.malformed, (unsigned long long)guesses, (double)st.rtt_ms);
        stop();
    }
}

static void test_timers(void) {
    chan_stats st;
    start(0, 0, &perfect, 8);
    run(30000);
    chan_get_stats(g_a.c, &st);
    /* Half a minute of nothing: about one question and one answer per second each way */
    CHECK(chan_state(g_a.c) == CHAN_OPEN && st.tx_packets >= 55 && st.tx_packets <= 70 && st.gap_longest < 1100000);
    /* The line goes dead: both give up after ten seconds and say why */
    const net_link dead = { .loss = 1 };
    net_sim_link(g_world, &dead);
    run(9000);
    CHECK(chan_state(g_a.c) == CHAN_OPEN && chan_state(g_b.c) == CHAN_OPEN);
    run(2500);
    CHECK(chan_state(g_a.c) == CHAN_CLOSED && chan_state(g_b.c) == CHAN_CLOSED && chan_reason(g_a.c, 0, 0) == NET_TIMEOUT);
    stop();

    /* Held back for three seconds, then everything at once: the longest silence and the rush after it are on record */
    start(0, 0, &perfect, 9);
    for (u32 i = 0; i < 100; i++) { send_numbered(&g_a, CHAN_UNRELIABLE, i + 1, 30); run(33); }
    chan_get_stats(g_b.c, &st);
    CHECK(st.gap_longest < 60000);
    for (u32 i = 0; i < 90; i++) {
        const net_link held = { .delay_ms = 2970 - 33 * (float)i };  /* whatever is sent in these three seconds arrives at the same moment */
        net_sim_link_of(g_a.sock, &held);
        send_numbered(&g_a, CHAN_UNRELIABLE, 200 + i, 30); run(33);
    }
    net_sim_link_of(g_a.sock, 0);
    run(4000);
    chan_get_stats(g_b.c, &st);
    if (getenv("NET_PRINT")) printf("gap %lld burst %u state %d\n", (long long)st.gap_longest, st.gap_burst, chan_state(g_b.c));
    CHECK(st.gap_longest > 2900000 && st.gap_longest < 3100000 && st.gap_burst >= 20 && chan_state(g_b.c) == CHAN_OPEN);
    chan_gap_reset(g_b.c);
    run(3000);
    chan_get_stats(g_b.c, &st);
    CHECK(st.gap_longest < 1100000 && st.gap_burst < 5);
    /* "Are you really there?" gets its answer */
    u8 pkt[NET_MAX_PACKET];
    const int len = chan_probe(g_b.c, net_now(g_b.sock), 0x1122334455667788ull, pkt);
    CHECK(len > 0 && len < 60);
    net_send(g_b.sock, &g_b.peer, pkt, len);
    run(100);
    CHECK(g_a.challenges == 1 && g_b.responses == 1 && g_b.response == 0x1122334455667788ull);
    stop();
}

/* What the line carries decides how fast a big message goes, not how much we would like to send */
static void test_pace(void) {
    chan_config cfg;
    chan_stats st;
    net_sim_stats ws;
    chan_defaults(&cfg);
    cfg.max_message[3] = 8 << 20;
    const net_link thin = { .delay_ms = 30, .bandwidth = 100000, .queue_ms = 150 };
    start(&cfg, &cfg, &thin, 10);
    enum { BIG = 2 << 20 };
    u8 *big = malloc(BIG);
    fill(big, 3, 0, BIG);
    CHECK(!chan_send_owned(g_a.c, 3, big, BIG));
    int ms = 0;
    for (; ms < 200000 && !g_b.kept; ms += 100) {
        if (ms % 500 == 0) send_numbered(&g_a, 0, (u32)(ms / 500), 100);
        run(100);
    }
    chan_get_stats(g_a.c, &st);
    net_sim_get_stats(g_world, &ws);
    const double share = (double)BIG / (ms * 1e-3) / 100000;
    printf("test_net_channel: 2 MB over a 100 kB/s line in %.1f s (%.0f%% of the line), %llu of %llu packets dropped by its queue, slowest small message %.0f ms\n",
           ms * 1e-3, share * 100, (unsigned long long)ws.queue_drops, (unsigned long long)ws.sent, (double)g_b.latency_max * 1e-3);
    CHECK(g_b.kept_len == BIG && share > 0.6 && share <= 1.0 && ws.queue_drops < ws.sent / 10 && !g_b.broken && g_b.latency_max < 1500000);
    stop();

    /* A cap set by the server owner */
    cfg.max_rate = 200000;
    start(&cfg, &cfg, &perfect, 11);
    big = malloc(BIG);
    fill(big, 3, 0, BIG);
    CHECK(!chan_send_owned(g_a.c, 3, big, BIG));
    for (ms = 0; ms < 60000 && !g_b.kept; ms += 100) run(100);
    const double rate = (double)BIG / (ms * 1e-3);
    CHECK(g_b.kept_len == BIG && rate > 170000 && rate < 215000);
    /* What waits too long is refused instead of piling up without end */
    int taken = 0;
    for (int i = 0; i < 100; i++) taken += !chan_send(g_a.c, 2, pattern, 60000 > CHAN_FRAGMENT ? 3000 : 0);
    CHECK(taken == (256 << 10) / 3000);
    u8 small[100] = { 0 };
    int unreliable = 0;
    for (int i = 0; i < 1000; i++) unreliable += !chan_send_unreliable(g_a.c, small, sizeof small, 0);
    CHECK(unreliable == 16384 / 106);
    stop();
}

int main(void) {
    if (sec_init()) return 1;
    const clock_t t0 = clock();
    test_basics();
    test_verdicts();
    test_rough();
    test_large();
    test_rogue();
    test_liar();
    test_timers();
    test_pace();
    printf("test_net_channel: %.2f s, %s\n", (double)(clock() - t0) / CLOCKS_PER_SEC, g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
