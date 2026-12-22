/* Damaged, replayed and made-up input for every layer above the bit encoding. Shared by test_net_fuzz (a fixed, short
 * run inside `make test`) and fuzz_net (as long as asked, any seed). The sanitizers catch what reads or writes where
 * it should not; the checks here catch what gets accepted although it should not. */
#pragma once
#include "net_fuzz_bits.h"
#include "net/host.h"

static u64 fz_done[4];           /* rounds per harness: bits, handshake, channel, host */

static int fz_mutate(rng *r, u8 *p, int len, int cap) {
    static const u32 odd[] = { 0, 1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000u, 0xffffffffu };
    if (len < 1) { p[0] = (u8)rng_u32(r); return 1; }
    switch (rng_below(r, 9)) {
    case 0: p[rng_below(r, (u32)len)] ^= (u8)(1u << rng_below(r, 8)); break;
    case 1: for (u32 k = 1 + rng_below(r, 8); k; k--) p[rng_below(r, (u32)len)] ^= (u8)(1u << rng_below(r, 8)); break;
    case 2: p[rng_below(r, (u32)len)] = (u8)rng_u32(r); break;
    case 3: len = (int)rng_below(r, (u32)len + 1); break;
    case 4: { const int more = (int)rng_below(r, (u32)(cap - len) + 1); for (int i = 0; i < more; i++) p[len + i] = (u8)rng_u32(r); len += more; break; }
    case 5: { const u32 v = odd[rng_below(r, COUNT(odd))]; const u32 at = rng_below(r, (u32)len); memcpy(p + at, &v, (size_t)mini(4, len - (int)at)); break; }
    case 6: { const u32 a = rng_below(r, (u32)len), b = rng_below(r, (u32)len), n = rng_below(r, (u32)len - maxi((int)a, (int)b) + 1); memmove(p + a, p + b, n); break; }
    case 7: p[0] = (u8)(rng_below(r, 2) ? rng_below(r, 16) : rng_u32(r)); break;
    default: for (u32 i = rng_below(r, (u32)len); i < (u32)len; i++) p[i] = (u8)rng_u32(r); break;
    }
    return len < 1 ? 1 : len;
}

/* --- handshake --- */

static struct { int ready; sec_identity server_id, client_id; sec_server sv; u8 app[SEC_APP_HASH], pw_key[32]; u64 joined, refused_change; } fz_hs;

static void fuzz_handshake_once(rng *r) {
    u8 hello[NET_MAX_PACKET + 64], reply[NET_MAX_PACKET + 64], copy[NET_MAX_PACKET + 64], plain[NET_MAX_PACKET], addr[18] = { 10, 0, 0, 7 };
    sec_client c;
    sec_pending pend;
    sec_session cs, ss;
    sec_joined who;
    u64 pn;
    if (!fz_hs.ready) {
        u8 seed[32] = { 1 };
        sec_identity_from_seed(&fz_hs.server_id, seed); seed[0] = 2;
        sec_identity_from_seed(&fz_hs.client_id, seed);
        memset(fz_hs.app, 7, sizeof fz_hs.app); memset(fz_hs.pw_key, 9, sizeof fz_hs.pw_key);
        sec_server_init(&fz_hs.sv, &fz_hs.server_id, fz_hs.app);
        fz_hs.ready = 1;
    }
    /* Half of the time with a password; the slow hash is left out here, the key is set by hand on both sides */
    fz_hs.sv.has_password = (u8)rng_below(r, 2);
    memcpy(fz_hs.sv.pw_key, fz_hs.pw_key, 32);
    const int work = rng_below(r, 4) == 0 ? 4 : 0;
    fz_hs.sv.work_bits = (u8)work;
    const u32 now = 100 + rng_below(r, 1000), id = rng_u32(r) | 1;
    const int damage = (int)rng_below(r, 8);       /* which message is changed on the way: 0..3, else none */
    int changed = 0, len, n;

    sec_client_start(&c, &fz_hs.client_id, fz_hs.app, rng_below(r, 2) ? fz_hs.server_id.pk : 0, work != 0);
    len = sec_client_hello(&c, hello);
    if (damage == 0) { memcpy(copy, hello, (size_t)len); len = fz_mutate(r, hello, len, NET_MAX_PACKET); }
    n = sec_server_filter(&fz_hs.sv, addr, sizeof addr, now, hello, len, reply);
    FZ_CHECK(n == -1 || (n > 0 && n <= len && n <= SEC_COOKIE_SIZE));           /* never a place in the server, never more than it got */
    if (n <= 0) return;
    if (damage == 1) n = fz_mutate(r, reply, n, NET_MAX_PACKET);
    sec_step step = sec_client_receive(&c, reply, n);
    if (step == SEC_WORK) {
        u64 nonce = 0;
        FZ_CHECK(c.work_bits <= SEC_WORK_MAX);
        if (c.work_bits > 12 || !sec_work_solve(c.cookie, fz_hs.client_id.pk, c.work_bits, 1 << 16, &nonce)) return;   /* a damaged demand: not paid here */
        sec_client_work(&c, nonce);
        step = SEC_HELLO;
    }
    if (step != SEC_HELLO) return;
    len = sec_client_hello(&c, hello);
    memcpy(copy, hello, (size_t)len);
    if (damage == 2) len = fz_mutate(r, hello, len, NET_MAX_PACKET);
    changed |= len != SEC_HELLO_SIZE || memcmp(copy, hello, SEC_HELLO_SIZE);
    n = sec_server_filter(&fz_hs.sv, addr, sizeof addr, now + rng_below(r, 50), hello, len, reply);
    if (n != 0) { FZ_CHECK(n == -1 || n <= len); return; }
    if (sec_server_accept(&fz_hs.sv, &pend, hello, len, id)) return;
    memcpy(reply, pend.reply, SEC_ACCEPT_SIZE);
    n = SEC_ACCEPT_SIZE;
    if (damage == 3) { n = fz_mutate(r, reply, n, NET_MAX_PACKET); changed |= n != SEC_ACCEPT_SIZE || memcmp(reply, pend.reply, SEC_ACCEPT_SIZE); }
    step = sec_client_receive(&c, reply, n);
    FZ_CHECK(!changed || (step != SEC_FINISH && step != SEC_PASSWORD));         /* a changed hello or answer never gets this far */
    if (step == SEC_PASSWORD) { sec_client_password(&c, fz_hs.pw_key); step = SEC_FINISH; }
    if (step != SEC_FINISH) return;
    len = sec_client_finish(&c, hello, &cs);
    FZ_CHECK(len == SEC_FINISH_SIZE);
    memcpy(copy, hello, SEC_FINISH_SIZE);
    if (damage == 4) { len = fz_mutate(r, hello, len, NET_MAX_PACKET); changed = len != SEC_FINISH_SIZE || memcmp(copy, hello, SEC_FINISH_SIZE); }
    const int done = !sec_server_finish(&fz_hs.sv, &pend, hello, len, &ss, &who);
    FZ_CHECK(done == !changed);
    if (!done) { fz_hs.refused_change++; return; }
    /* The demand for work travels in the open in the cookie answer: changed there, the client may pay too little, and the
     * server notices. Everything else was signed. */
    FZ_CHECK(!memcmp(who.key, fz_hs.client_id.pk, SEC_KEY) && who.password_ok && (who.work_ok || damage == 1));
    /* Both directions work, and a damaged or repeated packet never does */
    n = sec_seal(&cs, (const u8 *)"to the server", 13, hello, &pn);
    memcpy(copy, hello, (size_t)n);
    FZ_CHECK(sec_open(&ss, hello, n, plain, &pn) == 13 && !memcmp(plain, "to the server", 13) && sec_open(&ss, hello, n, plain, &pn) == -1);
    n = sec_seal(&ss, (const u8 *)"to the client", 13, hello, &pn);
    memcpy(copy, hello, (size_t)n);
    len = fz_mutate(r, hello, n, NET_MAX_PACKET);
    if (len != n || memcmp(copy, hello, (size_t)n)) FZ_CHECK(sec_open(&cs, hello, len, plain, &pn) == -1);
    FZ_CHECK(sec_open(&cs, copy, n, plain, &pn) == 13 && !memcmp(plain, "to the client", 13));
    fz_hs.joined++;
    /* Nonsense of any length into every entry point */
    len = (int)rng_below(r, NET_MAX_PACKET + 1);
    for (int i = 0; i < len && i < 256; i++) hello[i] = (u8)rng_u32(r);
    hello[0] = (u8)rng_below(r, 16);
    FZ_CHECK(sec_open(&cs, hello, len, plain, &pn) == -1 && sec_open(&ss, hello, len, plain, &pn) == -1);
    n = sec_server_filter(&fz_hs.sv, addr, sizeof addr, now, hello, len, reply);
    FZ_CHECK(n == -1 || (n > 0 && n <= len));
    sec_client_start(&c, &fz_hs.client_id, fz_hs.app, 0, 0);
    FZ_CHECK(sec_client_receive(&c, hello, len) == SEC_NONE);
}

/* --- channel: a peer with the right keys and no manners --- */

struct fz_stream { u64 next; u32 left; };
static struct { chan *c; sec_session rogue; u64 rounds; u32 messages, biggest, whole; int closed; struct fz_stream st[4], undo[4]; } fz_ch;
static int fz_ch_message(void *ctx, int stream, u8 *data, u32 len, int heap) {
    (void)ctx; (void)data;
    fz_ch.messages++;
    fz_ch.whole += heap != 0;
    if (len > fz_ch.biggest) fz_ch.biggest = len;
    FZ_CHECK(stream == CHAN_UNRELIABLE ? len <= CHAN_MAX_UNRELIABLE : stream >= 0 && stream < 3 && len <= (stream == 2 ? 4096u : 20000u));
    return 0;
}
static void fz_ch_verdict(void *ctx, u32 tag, int delivered) { (void)ctx; (void)delivered; FZ_CHECK(tag >= 1 && tag <= 1000); }

static void fuzz_channel_once(rng *r) {
    u8 plain[SEC_MAX_PLAIN + 64], pkt[NET_MAX_PACKET + 64], got[NET_MAX_PACKET];
    static u8 junk[4096];
    static i64 now;
    static u16 tokens[4096];       /* what the channel's own packets carried, so that some acknowledgements are right */
    static u64 newest;
    if (!fz_ch.c || fz_ch.rounds % 400 == 0 || chan_state(fz_ch.c) != CHAN_OPEN) {
        u8 c2s[64], s2c[64];
        sec_session s;
        chan_config cfg;
        fz_ch.closed += fz_ch.c && chan_state(fz_ch.c) == CHAN_CLOSED;
        chan_destroy(fz_ch.c);
        for (int i = 0; i < 64; i++) { c2s[i] = (u8)rng_u32(r); s2c[i] = (u8)rng_u32(r); }
        sec_session_start(&s, 1, c2s, s2c, 1);
        sec_session_start(&fz_ch.rogue, 0, c2s, s2c, 2);
        chan_defaults(&cfg);
        cfg.max_message[0] = cfg.max_message[1] = 20000; cfg.max_message[2] = 4096;
        cfg.hooks = (chan_hooks){ 0, fz_ch_message, fz_ch_verdict, 0, 0 };
        now = 5000000;
        fz_ch.c = chan_create(&cfg, &s, now);
        newest = 0;
        memset(fz_ch.st, 0, sizeof fz_ch.st);
    }
    fz_ch.rounds++;
    now += rng_below(r, 20) == 0 ? (i64)rng_below(r, 400000) : (i64)rng_below(r, 3000);
    /* The channel has things to say too; the rogue reads them to learn what it could honestly acknowledge */
    if (rng_below(r, 4) == 0) chan_send(fz_ch.c, (int)rng_below(r, 4), junk, rng_below(r, 3000));
    if (rng_below(r, 4) == 0) chan_send_unreliable(fz_ch.c, junk, rng_below(r, 300), 1 + rng_below(r, 1000));
    for (int k = 0, len; k < 8 && (len = chan_pack(fz_ch.c, now, pkt)) > 0; k++) {
        u64 pn = 0;
        FZ_CHECK(len <= NET_MAX_PACKET);
        const int n = sec_open(&fz_ch.rogue, pkt, len, got, &pn);
        FZ_CHECK(n >= 3);
        if (n >= 3) { tokens[pn & 4095] = (u16)(got[1] | got[2] << 8); newest = pn; }
    }
    /* A packet built by the rules, more or less */
    bitio b = bits_writer(plain, SEC_MAX_PLAIN);
    u32 v = rng_below(r, 2), type;
    u64 w;
    const u32 has_ack = v;
    v |= rng_below(r, 128) << 1; bits_uint(&b, &v, 0, 255);
    v = rng_below(r, 65536); bits_uint(&b, &v, 0, 65535);
    int wrong_ack = 0;             /* then the reader stops after the header: frames would only vanish */
    if (has_ack) {
        const u64 which = rng_below(r, 16) ? newest - mini((int)rng_below(r, 4), (int)newest) : rng_u32(r);
        wrong_ack = which > newest || rng_below(r, 16) == 0;
        v = (u32)which; bits_uint(&b, &v, 0, ~0u);
        v = wrong_ack ? rng_below(r, 65536) : tokens[which & 4095]; bits_uint(&b, &v, 0, 65535);
        v = rng_below(r, 3) ? ~0u : rng_u32(r); bits_uint(&b, &v, 0, ~0u);
    }
    for (int frames = wrong_ack ? 0 : (int)rng_below(r, 6); frames > 0 && !b.bad; frames--) {
        const bitio before = b;
        int last = 0;                  /* a frame the reader stops at: what follows it in the packet would never be seen */
        memcpy(fz_ch.undo, fz_ch.st, sizeof fz_ch.st);
        switch (rng_below(r, 10)) {
        case 0: type = 1; bits_uint(&b, &type, 0, 255); break;
        case 1: type = 3 + rng_below(r, 2); bits_uint(&b, &type, 0, 255); w = rng_u32(r); bits_raw(&b, &w, 64); break;
        case 2: type = 5; bits_uint(&b, &type, 0, 255); w = rng_below(r, 8) ? rng_below(r, 200) : rng_u32(r); last = w >= 200; bits_varint(&b, &w); bits_bytes(&b, junk, (size_t)(w < 200 ? w : 200)); break;
        case 3: type = rng_below(r, 256); bits_uint(&b, &type, 0, 255); last = 1; break;
        case 4: type = 6; bits_uint(&b, &type, 0, 255); v = rng_below(r, 140); last = v > 127; bits_uint(&b, &v, 0, 255); v = (u32)newest; bits_uint(&b, &v, 0, ~0u); v = tokens[newest & 4095]; bits_uint(&b, &v, 0, 65535); v = rng_u32(r); bits_uint(&b, &v, 0, ~0u); break;
        case 5: if (rng_below(r, 300)) break; type = 2; bits_uint(&b, &type, 0, 255); v = rng_below(r, 256); bits_uint(&b, &v, 0, 255); bits_string(&b, (char[CHAN_TEXT]){ "bye" }, CHAN_TEXT); bits_align(&b); break;
        default: {
            /* Stream fragments. Mostly what an honest sender would send next, so that messages really get put together;
             * now and then with a wrong number, flag or size. */
            struct fz_stream *const st = fz_ch.st;
            const u32 stream = rng_below(r, 16) ? rng_below(r, 3) : 3;
            u32 flags, total = 0, len;
            u64 seq = st[stream].next++;
            if (!st[stream].left) {
                total = rng_below(r, 3) ? rng_below(r, 1500) : 1 + rng_below(r, stream == 2 ? 4096 : 20000);
                len = mini((int)total, 1 + (int)rng_below(r, 1100));
                flags = len == total ? 4 : 8;
                st[stream].left = total - len;
            } else {
                len = mini((int)st[stream].left, 1 + (int)rng_below(r, 1100));
                st[stream].left -= len;
                flags = st[stream].left ? 0 : 4;
            }
            u64 said = len;
            switch (rng_below(r, 150)) {
            case 0: flags ^= 4; break;
            case 1: flags ^= 8; break;
            case 2: said = len + 1 + rng_below(r, 2000); last = 1; memcpy(fz_ch.st, fz_ch.undo, sizeof fz_ch.st); break;
            case 3: total = rng_u32(r); flags |= 8; break;
            case 4: seq += 1 + rng_below(r, 80); memcpy(fz_ch.st, fz_ch.undo, sizeof fz_ch.st); break;   /* a wrong number; the right one follows later */
            case 5: seq = (u64)rng_u32(r) << 32 | rng_u32(r); memcpy(fz_ch.st, fz_ch.undo, sizeof fz_ch.st); break;
            case 6: st[stream].next--; break;                                   /* the same number again */
            case 7: st[stream].left += 1 + rng_below(r, 3000); break;          /* goes on past the announced end */
            case 8: len = 0; break;
            default: break;
            }
            type = 0x10 | stream | flags; bits_uint(&b, &type, 0, 255);
            bits_varint(&b, &seq);
            if (flags & 8) { w = total; bits_varint(&b, &w); }
            bits_varint(&b, &said);
            bits_bytes(&b, junk, len);
            break;
        }
        }
        if (b.bad) { b = before; b.bad = 0; memcpy(fz_ch.st, fz_ch.undo, sizeof fz_ch.st); break; }   /* did not fit: as if never tried */
        if (last) break;
    }
    int n = (int)bits_size(&b);
    if (fz_ch.rounds % 400 >= 250 && rng_below(r, 3) == 0) n = mini(fz_mutate(r, plain, n, SEC_MAX_PLAIN), SEC_MAX_PLAIN);   /* late in a channel's life: any bytes at all */
    if (rng_below(r, 30) == 0) fz_ch.rogue.tx_pn += rng_below(r, 3000);        /* gaps in the numbering */
    int len = sec_seal(&fz_ch.rogue, plain, n, pkt, 0);
    chan_stats before, after;
    chan_get_stats(fz_ch.c, &before);
    FZ_CHECK(chan_receive(fz_ch.c, now, pkt, len) == 0);                       /* genuine as far as the keys go */
    FZ_CHECK(chan_receive(fz_ch.c, now, pkt, len) == -1);                      /* and only once */
    if (chan_state(fz_ch.c) == CHAN_CLOSED) return;
    /* Damaged on the wire it is not ours at all */
    memcpy(got, pkt, (size_t)len);
    const int bent = fz_mutate(r, pkt, len, NET_MAX_PACKET);
    chan_get_stats(fz_ch.c, &before);
    if (bent != len || memcmp(got, pkt, (size_t)len)) {
        FZ_CHECK(chan_receive(fz_ch.c, now, pkt, bent) == -1);
        chan_get_stats(fz_ch.c, &after);
        FZ_CHECK(after.messages_in == before.messages_in && after.malformed == before.malformed && after.rx_packets == before.rx_packets);
    }
    chan_get_stats(fz_ch.c, &after);
    FZ_CHECK(after.queued[0] <= (1 << 20) && after.queued[3] <= (80u << 20) && after.in_flight <= 256 * 1200);
}

/* --- hosts: a small server with honest clients, and copies of their packets bent and sent again from anywhere --- */

enum { FZ_CLIENTS = 3, FZ_KEPT = 64 };
static struct {
    net_sim *w; host *server, *client[FZ_CLIENTS];
    sec_identity ids[FZ_CLIENTS + 1];
    host_conn conn[FZ_CLIENTS];
    net_addr server_addr;
    u32 sent[FZ_CLIENTS], got[FZ_CLIENTS], back[FZ_CLIENTS], wrong, connects, drops, mute, injecting, why[NET_REASONS];
    struct { net_addr from, to; int len; u8 data[NET_MAX_PACKET]; } kept[FZ_KEPT];
    u32 kept_count;
    u64 rounds, injected, too_big;
    rng tap_rng;
} fz_h;

static int fz_tap(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len) {
    (void)ctx;
    if (fz_h.injecting) return 1;
    /* what the server answers to a made-up sender must not be larger than what that one sent */
    if (net_addr_same(from, &fz_h.server_addr) && fz_h.mute && to->ip[12] == 172) { if (*len > (int)fz_h.mute) fz_h.too_big++; return 1; }
    const u32 at = fz_h.kept_count < FZ_KEPT ? fz_h.kept_count++ : rng_below(&fz_h.tap_rng, FZ_KEPT);
    fz_h.kept[at].from = *from; fz_h.kept[at].to = *to; fz_h.kept[at].len = *len;
    memcpy(fz_h.kept[at].data, data, (size_t)*len);
    return 1;
}

static void fz_host_events(void) {
    host_event e;
    u32 number;
    while (host_next(fz_h.server, &e)) {
        if (e.type != HOST_MESSAGE || e.stream != 0 || e.len < 8) continue;
        memcpy(&number, e.data, 4);
        const u32 who = e.data[4];
        if (who >= FZ_CLIENTS || number != fz_h.got[who]) { fz_h.wrong++; continue; }
        fz_h.got[who]++;
        host_send(fz_h.server, e.conn, 1, e.data, e.len);                      /* and back again */
    }
    for (u32 i = 0; i < FZ_CLIENTS; i++) while (host_next(fz_h.client[i], &e)) {
        if (e.type == HOST_CONNECTED) fz_h.connects++;
        if (e.type == HOST_DISCONNECTED) { fz_h.drops++; fz_h.conn[i] = 0; fz_h.why[e.reason < NET_REASONS ? e.reason : 0]++; }
        if (e.type != HOST_MESSAGE || e.stream != 1 || e.len < 8) continue;
        memcpy(&number, e.data, 4);
        if (e.data[4] != i || number != fz_h.back[i]) fz_h.wrong++; else fz_h.back[i]++;
    }
}
static void fz_host_run(int ms) {
    for (int t = 0; t < ms; t++) {
        host_update(fz_h.server);
        for (int i = 0; i < FZ_CLIENTS; i++) host_update(fz_h.client[i]);
        fz_host_events();
        net_sim_advance(fz_h.w, 1000);
    }
}
static void fz_host_end(void) {
    if (!fz_h.w) return;
    for (int i = 0; i < FZ_CLIENTS; i++) host_destroy(fz_h.client[i]);
    host_destroy(fz_h.server);
    net_sim_destroy(fz_h.w);
    fz_h.w = 0;
}

static void fuzz_host_once(rng *r) {
    u8 pkt[NET_MAX_PACKET + 64];
    if (!fz_h.w || fz_h.rounds % 3000 == 0) {
        /* a fresh world now and then: new keys, new numbers, and a check that the old one ended cleanly */
        const net_link l = { .delay_ms = 4, .jitter_ms = 2, .loss = 0.01f };
        host_config c;
        u8 seed[32] = { 0 };
        fz_host_end();
        fz_h.w = net_sim_create(rng_u32(r));
        net_sim_link(fz_h.w, &l);
        fz_h.tap_rng = rng_seed(rng_u32(r));
        net_addr_parse(&fz_h.server_addr, "10.0.0.1:7777", 0);
        for (u32 i = 0; i <= FZ_CLIENTS; i++) { seed[0] = (u8)(i + 1); seed[1] = (u8)rng_u32(r); sec_identity_from_seed(&fz_h.ids[i], seed); }
        host_defaults(&c, 1);
        c.identity = &fz_h.ids[FZ_CLIENTS]; c.sim = fz_h.w; c.sim_addr = "10.0.0.1:7777"; c.name = "fuzz";
        fz_h.server = host_create(&c);
        for (u32 i = 0; i < FZ_CLIENTS; i++) {
            char addr[32];
            snprintf(addr, sizeof addr, "10.0.1.%u:4000", i + 1);
            host_defaults(&c, 0);
            c.identity = &fz_h.ids[i]; c.sim = fz_h.w; c.sim_addr = addr;
            fz_h.client[i] = host_create(&c);
            fz_h.conn[i] = 0;
            fz_h.sent[i] = fz_h.got[i] = fz_h.back[i] = 0;
        }
        fz_h.kept_count = 0;
        net_sim_tap(fz_h.w, fz_tap, 0);
    }
    fz_h.rounds++;
    for (u32 i = 0; i < FZ_CLIENTS; i++) {
        if (!fz_h.conn[i]) {
            /* dropped (a forged refusal can do that, see the document) or new: join again; its messages start over */
            fz_h.conn[i] = host_connect(fz_h.client[i], "10.0.0.1:7777", 0, 0, rng_below(r, 2) ? fz_h.ids[FZ_CLIENTS].pk : 0);
            fz_h.sent[i] = fz_h.got[i] = fz_h.back[i] = 0;
        } else if (host_open(fz_h.client[i], fz_h.conn[i]) && rng_below(r, 3) == 0 && fz_h.sent[i] - fz_h.back[i] < 50) {
            u8 m[64] = { 0 };
            memcpy(m, &fz_h.sent[i], 4); m[4] = (u8)i;
            if (!host_send(fz_h.client[i], fz_h.conn[i], 0, m, 8 + rng_below(r, 56))) fz_h.sent[i]++;
        }
    }
    /* Bent copies of what really went over the wire, from the true sender or from anywhere */
    for (int k = (int)rng_below(r, 4); k > 0 && fz_h.kept_count; k--) {
        const u32 at = rng_below(r, fz_h.kept_count);
        net_addr from = fz_h.kept[at].from;
        int len = fz_h.kept[at].len;
        memcpy(pkt, fz_h.kept[at].data, (size_t)len);
        if (rng_below(r, 8)) len = mini(fz_mutate(r, pkt, len, NET_MAX_PACKET), NET_MAX_PACKET);
        if (rng_below(r, 3) == 0) { from.ip[12] = 172; from.ip[13] = (u8)rng_u32(r); from.ip[15] = (u8)rng_u32(r); from.port = (u16)(1 + rng_below(r, 60000)); }
        fz_h.injecting = 1;
        net_sim_inject(fz_h.w, &from, &fz_h.kept[at].to, pkt, len);
        fz_h.injecting = 0;
        fz_h.injected++;
        /* a stranger's packet is answered, if at all, with no more than it brought */
        if (from.ip[12] == 172 && net_addr_same(&fz_h.kept[at].to, &fz_h.server_addr)) { fz_h.mute = (u32)len; fz_host_run(8); fz_h.mute = 0; }
    }
    fz_host_run(2);
    FZ_CHECK(fz_h.wrong == 0 && fz_h.too_big == 0);
    if (fz_h.rounds % 3000 == 2999) {
        /* After the storm everything that was said has arrived, in order, and come back */
        for (int wait = 0; wait < 15000; wait += 50) {
            int settled = 1;
            for (u32 i = 0; i < FZ_CLIENTS; i++) {
                if (!fz_h.conn[i]) fz_h.conn[i] = host_connect(fz_h.client[i], "10.0.0.1:7777", 0, 0, 0), fz_h.sent[i] = fz_h.got[i] = fz_h.back[i] = 0;
                settled &= host_open(fz_h.client[i], fz_h.conn[i]) && fz_h.back[i] == fz_h.sent[i];
            }
            if (settled) break;
            fz_host_run(50);
        }
        for (u32 i = 0; i < FZ_CLIENTS; i++) FZ_CHECK(host_open(fz_h.client[i], fz_h.conn[i]) && fz_h.back[i] == fz_h.sent[i] && fz_h.got[i] == fz_h.sent[i]);
        FZ_CHECK(host_count(fz_h.server) == FZ_CLIENTS && fz_h.wrong == 0);
    }
}

static void fuzz_net_once(rng *r, int which) {
    switch (which) {
    case 0: fuzz_bits_once(r); break;
    case 1: fuzz_handshake_once(r); break;
    case 2: fuzz_channel_once(r); break;
    default: fuzz_host_once(r); break;
    }
    fz_done[which]++;
}
static void fuzz_net_end(void) { fz_host_end(); chan_destroy(fz_ch.c); fz_ch.c = 0; }
static void fuzz_net_report(const char *who) {
    printf("%s: %llu bit layouts, %llu handshakes (%llu completed, %llu stopped by a changed last message), %llu channel packets (%u messages out of them, %u put together from fragments, %d closes), %llu host rounds (%llu bent packets, %u joins, %u drops)\n",
           who, (unsigned long long)fz_done[0], (unsigned long long)fz_done[1], (unsigned long long)fz_hs.joined, (unsigned long long)fz_hs.refused_change,
           (unsigned long long)fz_done[2], fz_ch.messages, fz_ch.whole, fz_ch.closed, (unsigned long long)fz_done[3], (unsigned long long)fz_h.injected, fz_h.connects, fz_h.drops);
    for (int i = 0; i < NET_REASONS; i++) if (fz_h.why[i]) printf("%s: %u clients dropped with \"%s\"\n", who, fz_h.why[i], net_reason_text(i));
}
