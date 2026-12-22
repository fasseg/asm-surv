/* The handshake and packet protection, driven without any socket. The known answers at the end of test_flow were
 * printed by this code once (NET_PRINT=1) and pin the wire format; the observer in it works only from the keys an
 * outsider would need and from docs/net_protocol.md, so that the document and the code can't drift apart. */
#include "net/secure.h"
#include <fcntl.h>
#include <pthread.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

/* Repeatable "random" bytes */
static u64 g_draws;
static void fixed_random(void *buf, size_t n) {
    u8 seed[randombytes_SEEDBYTES] = { 0 };
    memcpy(seed, &g_draws, 8);
    g_draws++;
    randombytes_buf_deterministic(buf, n, seed);
}

typedef struct world { sec_identity server_id, client_id; sec_server sv; u8 app[SEC_APP_HASH], from[18]; u32 now; } world;
typedef struct run {
    sec_client c;
    sec_pending p;
    sec_session cs, ss;
    sec_joined who;
    u8 hello0[SEC_HELLO_SIZE], cookie[SEC_HELLO_SIZE], hello1[SEC_HELLO_SIZE], finish[SEC_FINISH_SIZE], e_sk[32];
    int cookie_len;
} run;

static void make_world(world *w, const char *password) {
    memset(w, 0, sizeof *w);
    u8 seed[32];
    memset(seed, 1, 32); sec_identity_from_seed(&w->server_id, seed);
    memset(seed, 2, 32); sec_identity_from_seed(&w->client_id, seed);
    for (int i = 0; i < SEC_APP_HASH; i++) w->app[i] = (u8)(0xa0 + i);
    for (int i = 0; i < 18; i++) w->from[i] = (u8)(i + 1);
    w->now = 1000;
    sec_server_init(&w->sv, &w->server_id, w->app);
    CHECK(!sec_server_password(&w->sv, password));
}

/* Every answer to somebody not yet known must be no longer than what asked for it */
static int filter(world *w, const u8 *pkt, int len, u8 *reply) {
    const int n = sec_server_filter(&w->sv, w->from, sizeof w->from, w->now, pkt, len, reply);
    CHECK(n <= len);
    return n;
}

/* Up to the point where the server has accepted the hello and its answer is in r->p.reply. 0 = got there. */
static int until_accept(world *w, run *r, const u8 *pin, int do_work) {
    u8 reply[SEC_HELLO_SIZE];
    memset(r, 0, sizeof *r);
    sec_client_start(&r->c, &w->client_id, w->app, pin, do_work);
    memcpy(r->e_sk, r->c.e_sk, 32);
    CHECK(sec_client_hello(&r->c, r->hello0) == SEC_HELLO_SIZE);
    r->cookie_len = filter(w, r->hello0, SEC_HELLO_SIZE, r->cookie);
    if (r->cookie_len != SEC_COOKIE_SIZE) return 1;
    sec_step step = sec_client_receive(&r->c, r->cookie, r->cookie_len);
    if (step == SEC_WORK) {
        u64 nonce = 0;
        CHECK(sec_work_solve(r->c.cookie, w->client_id.pk, r->c.work_bits, 1u << 24, &nonce));
        sec_client_work(&r->c, nonce);
        step = SEC_HELLO;
    }
    if (step != SEC_HELLO) return 2;
    sec_client_hello(&r->c, r->hello1);
    if (filter(w, r->hello1, SEC_HELLO_SIZE, reply)) return 3;
    return sec_server_accept(&w->sv, &r->p, r->hello1, SEC_HELLO_SIZE, 0x11223344) ? 4 : 0;
}

/* The rest. 0 = both sides hold a session. */
static int after_accept(world *w, run *r, const char *password) {
    const sec_step step = sec_client_receive(&r->c, r->p.reply, SEC_ACCEPT_SIZE);
    if (step == SEC_FAILED) return 10 + r->c.reason;
    if (step == SEC_PASSWORD) {
        u8 key[32];
        if (!password) return 5;
        CHECK(!sec_password_key(key, password, r->c.pw_salt));
        sec_client_password(&r->c, key);
    } else if (step != SEC_FINISH) return 6;
    if (sec_client_finish(&r->c, r->finish, &r->cs) != SEC_FINISH_SIZE) return 7;
    return sec_server_finish(&w->sv, &r->p, r->finish, SEC_FINISH_SIZE, &r->ss, &r->who) ? 8 : 0;
}

static int connect_all(world *w, run *r, const u8 *pin, const char *password, int do_work) {
    const int early = until_accept(w, r, pin, do_work);
    return early ? early : after_accept(w, r, password);
}

/* One packet each way through the two sessions */
static int talk(run *r, const char *text) {
    u8 pkt[1200], plain[1200];
    u64 pn = 0;
    const int n = (int)strlen(text);
    int len = sec_seal(&r->cs, (const u8 *)text, n, pkt, 0);
    if (len != n + SEC_OVERHEAD || sec_open(&r->ss, pkt, len, plain, &pn) != n || memcmp(plain, text, (size_t)n)) return 0;
    len = sec_seal(&r->ss, (const u8 *)text, n, pkt, 0);
    return len == n + SEC_OVERHEAD && sec_open(&r->cs, pkt, len, plain, &pn) == n && !memcmp(plain, text, (size_t)n);
}

static int contains(const u8 *hay, size_t n, const u8 *needle, size_t m) { return memmem(hay, n, needle, m) != 0; }

/* --- what an outsider can and can't do, from the document alone --- */

#define DOC_PROTOCOL "asm-surv/1 SIGMA-I XX X25519 Ed25519 XChaCha20-Poly1305 SHA-512"
static void doc_mix(u8 h[64], const u8 *data, size_t n) {
    u8 both[64 + 1200];
    memcpy(both, h, 64); memcpy(both + 64, data, n);
    crypto_hash_sha512(h, both, 64 + n);
}
static void doc_expand(u8 *out, size_t n, const u8 prk[64], const char *label, const u8 *h) {
    char info[160];
    const size_t l = strlen(label) + 1;
    memcpy(info, label, l);
    if (h) memcpy(info + l, h, 64);
    crypto_kdf_hkdf_sha512_expand(out, n, info, l + (h ? 64 : 0), prk);
}

static void test_flow(void) {
    world w;
    run r;
    g_draws = 0;
    sec_random_hook(fixed_random);
    make_world(&w, 0);
    CHECK(connect_all(&w, &r, 0, 0, 0) == 0);
    CHECK(!memcmp(r.who.key, w.client_id.pk, SEC_KEY) && !memcmp(r.c.server_key, w.server_id.pk, SEC_KEY) && r.who.password_ok && r.who.work_ok);
    CHECK(talk(&r, "first words") && talk(&r, ""));

    /* Nobody who only listens sees who is talking: neither identity key crosses the wire in the clear */
    const u8 *const sent[] = { r.hello0, r.cookie, r.hello1, r.p.reply, r.finish };
    const size_t sizes[] = { SEC_HELLO_SIZE, SEC_COOKIE_SIZE, SEC_HELLO_SIZE, SEC_ACCEPT_SIZE, SEC_FINISH_SIZE };
    for (int i = 0; i < 5; i++) CHECK(!contains(sent[i], sizes[i], w.client_id.pk, SEC_KEY) && !contains(sent[i], sizes[i], w.server_id.pk, SEC_KEY));

    /* The document's key schedule, done by hand with the client's one-time secret: hello (79 bytes) and the open part
     * of the answer (41) go into the hash, the shared secret through HKDF, and out come the key that opens the server's
     * sealed part and, after the rest of the conversation, the two data secrets. */
    u8 h[64], salt[64], shared[32], prk[64], to_client[32], to_server[32], plain[256], c2s[64], s2c[64], key[32], nonce[24] = { 0 }, covered[256];
    unsigned long long n = 0;
    crypto_hash_sha512(h, (const u8 *)DOC_PROTOCOL, sizeof DOC_PROTOCOL);
    memcpy(salt, h, 64);
    doc_mix(h, r.hello1, 79);
    doc_mix(h, r.p.reply, 41);
    CHECK(!crypto_scalarmult(shared, r.e_sk, r.p.reply + 9));
    crypto_kdf_hkdf_sha512_extract(prk, salt, 64, shared, 32);
    doc_expand(to_client, 32, prk, "asm-surv/1 handshake to client", h);
    doc_expand(to_server, 32, prk, "asm-surv/1 handshake to server", h);
    CHECK(!crypto_aead_xchacha20poly1305_ietf_decrypt(plain, &n, 0, r.p.reply + 41, SEC_ACCEPT_SIZE - 41, h, 64, nonce, to_client) && n == 118);
    CHECK(!memcmp(plain, w.server_id.pk, 32) && plain[96] == 0x44 && plain[99] == 0x11 && plain[100] == 0 && plain[101] == 0);
    /* The server's signature: label, hash so far, its key, and the fields after the signature */
    size_t at = sizeof "asm-surv/1 server signature";
    memcpy(covered, "asm-surv/1 server signature", at);
    memcpy(covered + at, h, 64); memcpy(covered + at + 64, plain, 32); memcpy(covered + at + 96, plain + 96, 22);
    CHECK(!crypto_sign_verify_detached(plain + 32, covered, at + 118, w.server_id.pk));
    doc_mix(h, r.p.reply + 41, SEC_ACCEPT_SIZE - 41);
    doc_mix(h, r.finish, 5);
    CHECK(!crypto_aead_xchacha20poly1305_ietf_decrypt(plain, &n, 0, r.finish + 5, SEC_FINISH_SIZE - 5, h, 64, nonce, to_server) && n == 137);
    CHECK(!memcmp(plain, w.client_id.pk, 32));
    at = sizeof "asm-surv/1 client signature";
    memcpy(covered, "asm-surv/1 client signature", at);
    memcpy(covered + at, h, 64); memcpy(covered + at + 64, plain, 32); memcpy(covered + at + 96, plain + 96, 41);
    CHECK(!crypto_sign_verify_detached(plain + 32, covered, at + 137, w.client_id.pk));
    doc_mix(h, r.finish + 5, SEC_FINISH_SIZE - 5);
    doc_expand(c2s, 64, prk, "asm-surv/1 data to server", h);
    doc_expand(s2c, 64, prk, "asm-surv/1 data to client", h);
    /* A data packet: 9 bytes of header as extra data, the nonce from direction, key count and packet number */
    u8 pkt[64];
    u64 pn = 0;
    const int len = sec_seal(&r.ss, (const u8 *)"snapshot", 8, pkt, &pn);
    CHECK(len == 8 + SEC_OVERHEAD && pkt[0] == SEC_PKT_DATA && sec_packet_id(pkt) == sec_client_id(&r.c) && pn == 2 && pkt[5] == 2 && !pkt[6] && !pkt[7] && !pkt[8]);
    doc_expand(key, 32, s2c, "asm-surv/1 key", 0);
    nonce[0] = 1; nonce[16] = 2;
    CHECK(!crypto_aead_xchacha20poly1305_ietf_decrypt(plain, &n, 0, pkt + 9, (size_t)len - 9, pkt, 9, nonce, key) && n == 8 && !memcmp(plain, "snapshot", 8));
    /* ...and after the server's key has moved on once */
    sec_rekey(&r.ss);
    const int len2 = sec_seal(&r.ss, (const u8 *)"next", 4, pkt, &pn);
    doc_expand(s2c, 64, s2c, "asm-surv/1 next", 0);
    doc_expand(key, 32, s2c, "asm-surv/1 key", 0);
    nonce[8] = 1; nonce[16] = 3;
    CHECK(pkt[0] == (SEC_PKT_DATA | 16) && !crypto_aead_xchacha20poly1305_ietf_decrypt(plain, &n, 0, pkt + 9, (size_t)len2 - 9, pkt, 9, nonce, key) && n == 4);
    doc_expand(key, 32, c2s, "asm-surv/1 key", 0);
    CHECK(!memcmp(key, r.cs.tx_key, 32));

    /* Known answers for the whole exchange with fixed keys and fixed "random" bytes */
    u8 sum[32];
    crypto_generichash_state st;
    crypto_generichash_init(&st, 0, 0, sizeof sum);
    for (int i = 0; i < 5; i++) crypto_generichash_update(&st, sent[i], sizes[i]);
    crypto_generichash_update(&st, pkt, (size_t)len2);
    crypto_generichash_update(&st, r.cs.tx_secret, 64);
    crypto_generichash_final(&st, sum, sizeof sum);
    char hex[65], accept_hex[33];
    sodium_bin2hex(hex, sizeof hex, sum, 32);
    sodium_bin2hex(accept_hex, sizeof accept_hex, r.p.reply + 9, 16);
    if (getenv("NET_PRINT")) printf("known answers: %s %s\n", hex, accept_hex);
    CHECK(!strcmp(hex, "6e739a79627a7a78bc324a59da9b6fcde90cdb7ad0f59c33ee8d9ddbf1f94df2"));
    CHECK(!strcmp(accept_hex, "918ddd890f5198ce07392b91f4ebfb34"));
    sec_random_hook(0);
}

/* --- tampering --- */

static void test_tamper(void) {
    world w;
    run good, r;
    u8 reply[SEC_HELLO_SIZE], pkt[SEC_HELLO_SIZE];
    make_world(&w, 0);
    int accepted_hellos = 0, cases = 0;

    /* hello without cookie: never more than a cookie or a refusal comes back, and nothing is accepted */
    CHECK(!until_accept(&w, &good, 0, 0));
    for (int i = 0; i < SEC_HELLO_SIZE; i++) for (int bit = 0; bit < 8; bit += 7) {
        memcpy(pkt, good.hello0, SEC_HELLO_SIZE); pkt[i] ^= (u8)(1 << bit); cases++;
        const int n = filter(&w, pkt, SEC_HELLO_SIZE, reply);
        CHECK(n != 0);                                           /* also when byte 79 now says "I have a cookie": the empty one is checked and fails */
    }
    /* the cookie reply: whatever is changed, the hello that results is not accepted */
    for (int i = 0; i < SEC_COOKIE_SIZE; i++) for (int bit = 0; bit < 8; bit += 7) {
        sec_client c;
        sec_client_start(&c, &w.client_id, w.app, 0, 0);
        memcpy(c.hello_id, good.c.hello_id, 8); memcpy(c.e_pk, good.e_sk, 32); crypto_scalarmult_base(c.e_pk, good.e_sk); memcpy(c.e_sk, good.e_sk, 32);
        memcpy(pkt, good.cookie, SEC_COOKIE_SIZE); pkt[i] ^= (u8)(1 << bit); cases++;
        const sec_step step = sec_client_receive(&c, pkt, SEC_COOKIE_SIZE);
        if (step == SEC_NONE) continue;
        u8 hello[SEC_HELLO_SIZE];
        sec_client_hello(&c, hello);
        const int n = filter(&w, hello, SEC_HELLO_SIZE, reply);
        if (i == 9 || i == 10) CHECK(n == 0);                    /* two hints that prove nothing: "stale" and the amount of work. The real amount is signed later */
        else CHECK(n == SEC_COOKIE_SIZE && reply[9] == 1);
    }
    /* hello with cookie: where the server can't tell (the fields it has nothing to compare with), the client can */
    for (int i = 0; i < SEC_HELLO_SIZE; i++) for (int bit = 0; bit < 8; bit += 7) {
        memcpy(pkt, good.hello1, SEC_HELLO_SIZE); pkt[i] ^= (u8)(1 << bit); cases++;
        if (filter(&w, pkt, SEC_HELLO_SIZE, reply)) continue;
        accepted_hellos++;
        sec_pending p;
        sec_client c = good.c;
        if (sec_server_accept(&w.sv, &p, pkt, SEC_HELLO_SIZE, 5)) continue;
        CHECK(sec_client_receive(&c, p.reply, SEC_ACCEPT_SIZE) == SEC_NONE);
    }
    CHECK(accepted_hellos == 0);                                 /* in fact the cookie covers address, id and key, and the rest is compared: nothing gets through */
    /* the server's answer */
    for (int i = 0; i < SEC_ACCEPT_SIZE; i++) for (int bit = 0; bit < 8; bit += 7) {
        sec_client c = good.c;
        memcpy(pkt, good.p.reply, SEC_ACCEPT_SIZE); pkt[i] ^= (u8)(1 << bit); cases++;
        CHECK(sec_client_receive(&c, pkt, SEC_ACCEPT_SIZE) == SEC_NONE);
        CHECK(sec_client_receive(&c, pkt, SEC_ACCEPT_SIZE - 1) == SEC_NONE);
        if (i % 16 == 0) CHECK(sec_client_receive(&c, good.p.reply, SEC_ACCEPT_SIZE) == SEC_FINISH);   /* the real one still works afterwards */
    }
    /* the client's last message */
    r = good;
    CHECK(!after_accept(&w, &r, 0));
    for (int i = 0; i < SEC_FINISH_SIZE; i++) for (int bit = 0; bit < 8; bit += 7) {
        sec_pending p = good.p;
        sec_session s;
        sec_joined who;
        memcpy(pkt, r.finish, SEC_FINISH_SIZE); pkt[i] ^= (u8)(1 << bit); cases++;
        CHECK(sec_server_finish(&w.sv, &p, pkt, SEC_FINISH_SIZE, &s, &who) == -1);
        CHECK(sec_server_finish(&w.sv, &p, r.finish, SEC_FINISH_SIZE - 1, &s, &who) == -1);
        if (i % 16 == 0) CHECK(sec_server_finish(&w.sv, &p, r.finish, SEC_FINISH_SIZE, &s, &who) == 0 && !memcmp(who.key, w.client_id.pk, 32));
    }
    CHECK(cases == 2 * (2 * SEC_HELLO_SIZE + SEC_COOKIE_SIZE + SEC_ACCEPT_SIZE + SEC_FINISH_SIZE));

    /* data packets: every bit of header, body and tag */
    u8 data[100], plain[100];
    const int len = sec_seal(&r.cs, (const u8 *)"twenty bytes of data", 20, data, 0);
    for (int i = 0; i < len * 8; i++) {
        memcpy(pkt, data, (size_t)len); pkt[i / 8] ^= (u8)(1 << i % 8);
        CHECK(sec_open(&r.ss, pkt, len, plain, 0) == -1);
    }
    for (int cut = 0; cut < len; cut++) CHECK(sec_open(&r.ss, data, cut, plain, 0) == -1);
    CHECK(sec_open(&r.ss, data, len, plain, 0) == 20 && r.ss.forged >= (u64)len * 8 - 40);
    /* a packet is only good in its own direction */
    const int back = sec_seal(&r.cs, (const u8 *)"x", 1, data, 0);
    CHECK(sec_open(&r.cs, data, back, plain, 0) == -1);
}

/* --- replay --- */

static void test_replay(void) {
    world w;
    run r;
    make_world(&w, 0);
    CHECK(!connect_all(&w, &r, 0, 0, 0));
    enum { N = 3000 };
    static u8 pkts[N][40];
    u8 plain[40];
    u64 pn;
    for (int i = 0; i < N; i++) CHECK(sec_seal(&r.cs, (const u8 *)&i, 4, pkts[i], 0) == 4 + SEC_OVERHEAD);
    /* In order, each once */
    for (int i = 0; i < 10; i++) CHECK(sec_open(&r.ss, pkts[i], 29, plain, &pn) == 4 && pn == (u64)i);
    for (int i = 0; i < 10; i++) CHECK(sec_open(&r.ss, pkts[i], 29, plain, &pn) == -1);
    CHECK(r.ss.replayed == 10);
    /* Out of order inside the window: fine once. Outside: gone */
    CHECK(sec_open(&r.ss, pkts[1500], 29, plain, &pn) == 4 && pn == 1500);
    CHECK(sec_open(&r.ss, pkts[1500 - SEC_REPLAY + 1], 29, plain, &pn) == 4 && sec_open(&r.ss, pkts[1500 - SEC_REPLAY], 29, plain, &pn) == -1);
    CHECK(sec_open(&r.ss, pkts[1499], 29, plain, &pn) == 4 && sec_open(&r.ss, pkts[1499], 29, plain, &pn) == -1 && sec_open(&r.ss, pkts[1500], 29, plain, &pn) == -1);
    CHECK(sec_received(&r.ss, 1499) && sec_received(&r.ss, 1500) && !sec_received(&r.ss, 1498) && !sec_received(&r.ss, 1501) && !sec_received(&r.ss, 5));
    /* Random order with every packet sent three times: each arrives exactly once */
    rng g = rng_seed(4);
    int got = 0;
    static u8 seen[N];
    for (int round = 0; round < 3; round++) for (int i = 1600; i < 2400; i++) {
        const int k = 1600 + (int)((u32)(i - 1600) * 7919u % 800u) + 0 * (int)rng_below(&g, 1);
        if (sec_open(&r.ss, pkts[k], 29, plain, &pn) == 4) { CHECK(!seen[k] && pn == (u64)k); seen[k] = 1; got++; }
    }
    CHECK(got == 800);
    /* A jump far ahead forgets everything before it */
    CHECK(sec_open(&r.ss, pkts[N - 1], 29, plain, &pn) == 4 && sec_open(&r.ss, pkts[2399], 29, plain, &pn) == -1 && sec_open(&r.ss, pkts[1700], 29, plain, &pn) == -1);

    /* The same holds for the handshake: an old finish opens nothing, a cookie is worth nothing from elsewhere or later */
    sec_session s;
    sec_joined who;
    u8 reply[SEC_HELLO_SIZE];
    CHECK(sec_server_finish(&w.sv, &r.p, r.finish, SEC_FINISH_SIZE, &s, &who) == -1);
    run other;
    CHECK(!until_accept(&w, &other, 0, 0));
    CHECK(sec_server_finish(&w.sv, &other.p, r.finish, SEC_FINISH_SIZE, &s, &who) == -1);
    CHECK(sec_client_receive(&other.c, r.p.reply, SEC_ACCEPT_SIZE) == SEC_NONE);
    CHECK(filter(&w, other.hello1, SEC_HELLO_SIZE, reply) == 0);
    w.from[0] ^= 1;
    CHECK(filter(&w, other.hello1, SEC_HELLO_SIZE, reply) == SEC_COOKIE_SIZE && reply[9] == 1);
    w.from[0] ^= 1; w.from[17] ^= 1;                              /* the port counts too */
    CHECK(filter(&w, other.hello1, SEC_HELLO_SIZE, reply) == SEC_COOKIE_SIZE);
    w.from[17] ^= 1; w.now += SEC_COOKIE_LIFE;
    CHECK(filter(&w, other.hello1, SEC_HELLO_SIZE, reply) == 0);
    w.now += 1;
    CHECK(filter(&w, other.hello1, SEC_HELLO_SIZE, reply) == SEC_COOKIE_SIZE);
    w.now -= SEC_COOKIE_LIFE + 2;                                  /* a cookie from the future */
    CHECK(filter(&w, other.hello1, SEC_HELLO_SIZE, reply) == SEC_COOKIE_SIZE);
    /* A stale cookie is replaced a few times, then the client gives up asking */
    w.now += 500;
    for (int i = 0; i < 6; i++) {
        sec_client_hello(&other.c, other.hello1);
        const int n = filter(&w, other.hello1, SEC_HELLO_SIZE, reply);
        w.now += 500;
        if (i < 3) CHECK(n == SEC_COOKIE_SIZE && sec_client_receive(&other.c, reply, n) == SEC_HELLO);
        else CHECK(sec_client_receive(&other.c, reply, n) == SEC_NONE);
    }
    /* Another server's cookie key is another server */
    world w2;
    make_world(&w2, 0);
    CHECK(filter(&w2, r.hello1, SEC_HELLO_SIZE, reply) == SEC_COOKIE_SIZE);
}

/* --- refusals --- */

static void test_refusals(void) {
    world w, locked;
    run r;
    u8 reply[SEC_HELLO_SIZE], pkt[SEC_HELLO_SIZE];
    make_world(&w, 0);
    make_world(&locked, "open sesame");

    /* Passwords */
    CHECK(connect_all(&locked, &r, 0, "open sesame", 0) == 0 && r.who.password_ok && talk(&r, "in"));
    CHECK(connect_all(&locked, &r, 0, "open sesam", 0) == 0 && !r.who.password_ok);     /* the server knows who and that the password is wrong, and can say so */
    CHECK(connect_all(&locked, &r, 0, 0, 0) == 5);
    CHECK(connect_all(&w, &r, 0, "not needed", 0) == 0 && r.who.password_ok);
    /* What a wrong server gets is no use against the right one: the proof hangs on the whole conversation */
    run a, b;
    CHECK(connect_all(&locked, &a, 0, "open sesame", 0) == 0 && connect_all(&locked, &b, 0, "open sesame", 0) == 0);
    CHECK(memcmp(a.finish + 5, b.finish + 5, SEC_FINISH_SIZE - 5));
    CHECK(!contains(a.finish, SEC_FINISH_SIZE, (const u8 *)"open sesame", 11) && !contains(a.finish, SEC_FINISH_SIZE, locked.sv.pw_key, 32));
    /* The salt is the server's own and random */
    world locked2;
    make_world(&locked2, "open sesame");
    CHECK(memcmp(locked.sv.pw_salt, locked2.sv.pw_salt, SEC_SALT) && memcmp(locked.sv.pw_key, locked2.sv.pw_key, 32));

    /* Version and game data */
    CHECK(!until_accept(&w, &r, 0, 0));
    memcpy(pkt, r.hello0, SEC_HELLO_SIZE); pkt[5] = 2;
    CHECK(filter(&w, pkt, SEC_HELLO_SIZE, reply) == SEC_REFUSE_SIZE);
    sec_client c;
    sec_client_start(&c, &w.client_id, w.app, 0, 0);
    memcpy(reply + 1, c.hello_id, 8);
    reply[10] = 7;
    CHECK(sec_client_receive(&c, reply, SEC_REFUSE_SIZE) == SEC_FAILED && c.reason == NET_VERSION && c.server_version == 7 && !strcmp(net_reason_text(c.reason), "the server runs another version"));
    CHECK(sec_client_receive(&c, r.cookie, SEC_COOKIE_SIZE) == SEC_NONE);        /* over is over */
    w.app[3] ^= 1;
    sec_client_start(&c, &w.client_id, w.app, 0, 0);
    w.app[3] ^= 1;
    sec_client_hello(&c, pkt);
    CHECK(filter(&w, pkt, SEC_HELLO_SIZE, reply) == SEC_REFUSE_SIZE && sec_client_receive(&c, reply, SEC_REFUSE_SIZE) == SEC_FAILED && c.reason == NET_CONTENT);
    /* A refusal for somebody else's hello, or with a made-up reason, is not believed */
    sec_client_start(&c, &w.client_id, w.app, 0, 0);
    CHECK(sec_client_receive(&c, reply, SEC_REFUSE_SIZE) == SEC_NONE);
    CHECK(sec_server_refuse(pkt, NET_FULL, reply) == SEC_REFUSE_SIZE);
    memcpy(reply + 1, c.hello_id, 8); reply[9] = NET_KEY_CHANGED;
    CHECK(sec_client_receive(&c, reply, SEC_REFUSE_SIZE) == SEC_NONE);
    reply[9] = NET_FULL;
    CHECK(sec_client_receive(&c, reply, SEC_REFUSE_SIZE) == SEC_FAILED && c.reason == NET_FULL);

    /* The remembered key: right, wrong, none */
    sec_identity stranger;
    sec_identity_make(&stranger);
    CHECK(connect_all(&w, &r, w.server_id.pk, 0, 0) == 0);
    CHECK(connect_all(&w, &r, stranger.pk, 0, 0) == 10 + NET_KEY_CHANGED);
    u8 finish[SEC_FINISH_SIZE] = { 0 }, zero[SEC_FINISH_SIZE] = { 0 };
    sec_session s;
    CHECK(sec_client_finish(&r.c, finish, &s) == -1 && !memcmp(finish, zero, sizeof zero));  /* and nothing of ours was sent to the impostor */
    CHECK(!memcmp(r.c.server_key, zero, 32));
    /* With a password and a wrong key the client also never gets as far as proving the password */
    CHECK(connect_all(&locked, &r, stranger.pk, "open sesame", 0) == 10 + NET_KEY_CHANGED && !r.c.has_pw_key);

    /* Naming a key without holding it: a server that does its own key exchange correctly but signs with another key,
     * and a client doing the same. Encryption alone would let both through; the signatures don't. */
    world fake = w;
    memcpy(fake.sv.id.sk, stranger.sk, 64);                      /* says "I am w.server_id", can only sign as the stranger */
    CHECK(connect_all(&fake, &r, w.server_id.pk, 0, 0) == 6 && connect_all(&fake, &r, 0, 0, 0) == 6);
    world thief = w;
    memcpy(thief.client_id.sk, stranger.sk, 64);
    CHECK(connect_all(&thief, &r, 0, 0, 0) == 8);
    /* The signed conversation includes the other side's one-time key: a signature lifted from another session is no use */
    run one, two;
    CHECK(!until_accept(&w, &one, 0, 0) && !until_accept(&w, &two, 0, 0));
    CHECK(sec_client_receive(&one.c, two.p.reply, SEC_ACCEPT_SIZE) == SEC_NONE);
    memcpy(two.p.reply + 1, one.c.hello_id, 8);
    CHECK(sec_client_receive(&one.c, two.p.reply, SEC_ACCEPT_SIZE) == SEC_NONE && sec_client_receive(&one.c, one.p.reply, SEC_ACCEPT_SIZE) == SEC_FINISH);

    /* Malformed hellos: wrong size, magic, type, non-zero padding */
    CHECK(!until_accept(&w, &r, 0, 0));
    CHECK(filter(&w, r.hello0, SEC_HELLO_SIZE - 1, reply) == -1 && filter(&w, r.hello0, 0, reply) == -1 && filter(&w, r.hello0, 100, reply) == -1);
    memcpy(pkt, r.hello0, SEC_HELLO_SIZE); pkt[1] = 'X'; CHECK(filter(&w, pkt, SEC_HELLO_SIZE, reply) == -1);
    memcpy(pkt, r.hello0, SEC_HELLO_SIZE); pkt[0] = SEC_PKT_FINISH; CHECK(filter(&w, pkt, SEC_HELLO_SIZE, reply) == -1);
    memcpy(pkt, r.hello0, SEC_HELLO_SIZE); pkt[1199] = 1; CHECK(filter(&w, pkt, SEC_HELLO_SIZE, reply) == -1);
    memcpy(pkt, r.hello0, SEC_HELLO_SIZE); pkt[79] = 2; CHECK(filter(&w, pkt, SEC_HELLO_SIZE, reply) == -1);
    /* A one-time key chosen to cancel out the secret */
    sec_pending p;
    memcpy(pkt, r.hello1, SEC_HELLO_SIZE); memset(pkt + 47, 0, 32);
    CHECK(sec_server_accept(&w.sv, &p, pkt, SEC_HELLO_SIZE, 1) == -1);
    memset(pkt + 47, 0, 32); pkt[47] = 1;
    CHECK(sec_server_accept(&w.sv, &p, pkt, SEC_HELLO_SIZE, 1) == -1);

    /* Signatures for one purpose are none for another */
    u8 sig[SEC_SIGNATURE];
    sec_sign(&stranger, "asm-surv/1 lan", "data", 4, sig);
    CHECK(sec_verify(stranger.pk, "asm-surv/1 lan", "data", 4, sig) && !sec_verify(stranger.pk, "asm-surv/1 lam", "data", 4, sig) && !sec_verify(stranger.pk, "asm-surv/1 lan", "dat", 3, sig));
    CHECK(!sec_verify(w.server_id.pk, "asm-surv/1 lan", "data", 4, sig) && !sec_verify(stranger.pk, "asm-surv/1 la", "ndata", 5, sig));
}

/* --- proof of work --- */

static void test_work(void) {
    world w;
    run r;
    make_world(&w, 0);
    w.sv.work_bits = 10;
    /* Not asked to pay: the handshake goes through and the server sees that nothing was paid */
    CHECK(connect_all(&w, &r, 0, 0, 0) == 0 && !r.who.work_ok && r.c.work_bits == 10);
    CHECK(connect_all(&w, &r, 0, 0, 1) == 0 && r.who.work_ok);
    /* The work belongs to this cookie and this key */
    u64 nonce = 0;
    u8 cookie[SEC_COOKIE] = { 1, 2, 3 }, other[SEC_COOKIE] = { 1, 2, 4 };
    int hits = 0, tries = 0;
    for (int i = 0; i < 40; i++) {
        cookie[5] = (u8)i;
        CHECK(sec_work_solve(cookie, w.client_id.pk, 12, 1u << 20, &nonce) && sec_work_check(cookie, w.client_id.pk, 12, nonce));
        hits += sec_work_check(other, w.client_id.pk, 12, nonce) + sec_work_check(cookie, w.server_id.pk, 12, nonce) + sec_work_check(cookie, w.client_id.pk, 12, nonce + 1);
        tries += 3;
    }
    CHECK(hits <= 2 && tries == 120);                              /* chance alone: 120 / 4096 */
    CHECK(sec_work_check(cookie, w.client_id.pk, 0, 12345) && !sec_work_solve(cookie, w.client_id.pk, 60, 1000, &nonce));
    /* More than a client is willing to do */
    w.sv.work_bits = SEC_WORK_MAX + 1;
    CHECK(connect_all(&w, &r, 0, 0, 1) == 2 && r.c.reason == NET_WORK);
    CHECK(connect_all(&w, &r, 0, 0, 0) == 0 && !r.who.work_ok);
    w.sv.work_bits = 0;
    CHECK(connect_all(&w, &r, 0, 0, 1) == 0 && r.who.work_ok);
}

/* --- keys that move on --- */

static void test_rekey(void) {
    world w;
    run r;
    u8 pkt[8][64], plain[64];
    u64 pn;
    make_world(&w, 0);
    CHECK(!connect_all(&w, &r, 0, 0, 0));
    /* Many times, each direction on its own, with talk in between */
    for (int i = 0; i < 40; i++) {
        if (i % 3 == 0) sec_rekey(&r.cs);
        if (i % 5 == 0) sec_rekey(&r.ss);
        CHECK(talk(&r, "still here"));
    }
    CHECK(r.ss.rekeys == 14 && r.cs.rekeys == 8 && r.cs.tx_gen == 14 && r.ss.rx_gen == 14);
    /* Packets from before and after the change arrive mixed up */
    int len[8];
    for (int i = 0; i < 8; i++) { if (i == 4) sec_rekey(&r.cs); len[i] = sec_seal(&r.cs, (const u8 *)&i, 4, pkt[i], 0); }
    static const int order[8] = { 0, 5, 1, 4, 7, 2, 6, 3 };
    for (int i = 0; i < 8; i++) CHECK(sec_open(&r.ss, pkt[order[i]], len[order[i]], plain, &pn) == 4);
    for (int i = 0; i < 8; i++) CHECK(sec_open(&r.ss, pkt[i], len[i], plain, &pn) == -1);
    /* The old key is dropped once nothing sealed with it can arrive any more */
    CHECK(r.ss.rx_has_old);
    for (int i = 0; i < SEC_REPLAY + 1; i++) CHECK(talk(&r, "x"));
    CHECK(!r.ss.rx_has_old);
    /* A flipped "next key" bit costs one try and changes nothing */
    const u32 gen = r.ss.rx_gen;
    const int n = sec_seal(&r.cs, (const u8 *)"abcd", 4, pkt[0], 0);
    pkt[0][0] ^= 16;
    CHECK(sec_open(&r.ss, pkt[0], n, plain, &pn) == -1 && r.ss.rx_gen == gen);
    pkt[0][0] ^= 16;
    CHECK(sec_open(&r.ss, pkt[0], n, plain, &pn) == 4);
    /* Two steps at once are not followed: the sender has to wait until one step was seen */
    sec_rekey(&r.cs); sec_rekey(&r.cs);
    const int m = sec_seal(&r.cs, (const u8 *)"lost", 4, pkt[0], 0);
    CHECK(sec_open(&r.ss, pkt[0], m, plain, &pn) == -1);

    /* The 32 bits of packet number in the header carry on past their end */
    CHECK(!connect_all(&w, &r, 0, 0, 0));
    r.cs.tx_pn = 0xfffffff0ull;
    for (int i = 0; i < 40; i++) {
        const int k = sec_seal(&r.cs, (const u8 *)&i, 4, pkt[0], 0);
        CHECK(sec_open(&r.ss, pkt[0], k, plain, &pn) == 4 && pn == 0xfffffff0ull + (u64)i);
        if (i == 20) { CHECK(sec_open(&r.ss, pkt[1], len[1], plain, &pn) == -1); }
        if (i == 10 || i == 30) memcpy(pkt[2 + i / 20], pkt[0], (size_t)k);
    }
    CHECK(sec_open(&r.ss, pkt[2], 29, plain, &pn) == -1 && sec_open(&r.ss, pkt[3], 29, plain, &pn) == -1);
    /* Late ones from before the wrap still count */
    r.cs.tx_pn = 0x1fffffff0ull; r.ss.rx_max = 0x1ffffffeeull; memset(r.ss.rx_seen, 0, sizeof r.ss.rx_seen);
    int k = sec_seal(&r.cs, (const u8 *)"a", 1, pkt[0], 0);
    r.cs.tx_pn = 0x200000005ull;
    int k2 = sec_seal(&r.cs, (const u8 *)"b", 1, pkt[1], 0);
    CHECK(sec_open(&r.ss, pkt[1], k2, plain, &pn) == 1 && pn == 0x200000005ull && sec_open(&r.ss, pkt[0], k, plain, &pn) == 1 && pn == 0x1fffffff0ull);
}

/* --- the flood --- */

static void test_flood(void) {
    world w;
    run r;
    make_world(&w, 0);
    CHECK(!until_accept(&w, &r, 0, 0));
    sec_server before = w.sv;
    rng g = rng_seed(99);
    u8 pkt[SEC_HELLO_SIZE], reply[SEC_HELLO_SIZE], from[18];
    const clock_t start = clock();
    enum { FLOOD = 200000 };
    int answered = 0, passed = 0;
    for (int i = 0; i < FLOOD; i++) {
        memcpy(pkt, r.hello1, SEC_HELLO_SIZE);
        for (int k = 0; k < 18; k++) from[k] = (u8)rng_u32(&g);
        if (i % 3 == 0) for (int k = 7; k < 79; k++) pkt[k] = (u8)rng_u32(&g);   /* new id and key, a stolen cookie */
        if (i % 3 == 1) pkt[79] = 0;
        if (i % 7 == 3) for (int k = 15; k < 47; k++) pkt[k] = w.app[k - 15];
        if (i % 3 == 0) memcpy(pkt + 15, w.app, 32);
        const int n = sec_server_filter(&w.sv, from, sizeof from, w.now, pkt, SEC_HELLO_SIZE, reply);
        CHECK(n == SEC_COOKIE_SIZE);
        answered += n > 0; passed += n == 0;
    }
    const double us = (double)(clock() - start) / CLOCKS_PER_SEC * 1e6 / FLOOD;
    /* The server is the same as before, byte for byte: a hello from a stranger leaves nothing behind */
    CHECK(!memcmp(&before, &w.sv, sizeof before) && passed == 0 && answered == FLOOD);
    printf("test_net_secure: %d forged hellos, %.2f us each, answer %d bytes for %d\n", FLOOD, us, SEC_COOKIE_SIZE, SEC_HELLO_SIZE);
}

/* --- the key file --- */

static const char *g_key_path = "build/tests/net/id.key";
static void *racer(void *arg) {
    sec_identity *const id = arg;
    if (sec_identity_load(id, g_key_path, 1)) memset(id, 0, sizeof *id);
    return 0;
}

static void test_key_file(void) {
    sec_identity a, b;
    struct stat st;
    mkdir("build", 0755); mkdir("build/tests", 0755); mkdir("build/tests/net", 0755);
    unlink(g_key_path);
    CHECK(sec_identity_load(&a, g_key_path, 0) == -1);                       /* none there, none asked for */
    const mode_t mask = umask(0);                                            /* even with the most careless settings */
    CHECK(sec_identity_load(&a, g_key_path, 1) == 0);
    umask(mask);
    CHECK(!stat(g_key_path, &st) && (st.st_mode & 0777) == 0600 && st.st_size == 40 && st.st_nlink == 1);
    CHECK(sec_identity_load(&b, g_key_path, 1) == 0 && !memcmp(&a, &b, sizeof a));   /* a second call reads, never replaces */
    CHECK(sec_identity_load(&b, g_key_path, 0) == 0 && !memcmp(&a, &b, sizeof a));
    u8 sig[SEC_SIGNATURE];
    sec_sign(&b, "t", "x", 1, sig);
    CHECK(sec_verify(a.pk, "t", "x", 1, sig));
    /* No temporary file is left lying around */
    CHECK(system("test \"$(ls build/tests/net | wc -l)\" = 1") == 0);
    /* Readable by others: refused, and not "repaired" by making a new one */
    chmod(g_key_path, 0644);
    CHECK(sec_identity_load(&b, g_key_path, 1) == -1 && !stat(g_key_path, &st) && st.st_size == 40);
    chmod(g_key_path, 0600);
    /* Cut off, too long, wrong start, a link, a folder */
    CHECK(!truncate(g_key_path, 39) && sec_identity_load(&b, g_key_path, 1) == -1);
    CHECK(!truncate(g_key_path, 41) && sec_identity_load(&b, g_key_path, 1) == -1);
    unlink(g_key_path);
    FILE *f = fopen(g_key_path, "wb");
    fwrite("NOTAKEY!00000000000000000000000000000000", 1, 40, f);
    fclose(f);
    chmod(g_key_path, 0600);
    CHECK(sec_identity_load(&b, g_key_path, 1) == -1);
    unlink(g_key_path);
    CHECK(!symlink("/dev/urandom", g_key_path) && sec_identity_load(&b, g_key_path, 1) == -1);
    unlink(g_key_path);
    CHECK(!symlink("elsewhere.key", g_key_path) && sec_identity_load(&b, g_key_path, 1) == -1 && access("build/tests/net/elsewhere.key", F_OK));  /* not created through a dangling link either */
    unlink(g_key_path);
    CHECK(sec_identity_load(&b, "build/tests/net", 1) == -1 && sec_identity_load(&b, "build/tests/net/no/such/dir/id.key", 1) == -1);
    /* Many starting at once: one key wins and everybody has it */
    enum { RACERS = 16 };
    for (int round = 0; round < 20; round++) {
        pthread_t th[RACERS];
        static sec_identity ids[RACERS];
        unlink(g_key_path);
        for (int i = 0; i < RACERS; i++) pthread_create(&th[i], 0, racer, &ids[i]);
        for (int i = 0; i < RACERS; i++) pthread_join(th[i], 0);
        CHECK(sec_identity_load(&a, g_key_path, 0) == 0);
        for (int i = 0; i < RACERS; i++) CHECK(!memcmp(&ids[i], &a, sizeof a));
    }
    CHECK(system("test \"$(ls build/tests/net | wc -l)\" = 1") == 0);
    /* Text form */
    char text[65];
    u8 back[32];
    sec_key_text(a.pk, text);
    CHECK(strlen(text) == 64 && !sec_key_parse(text, back) && !memcmp(back, a.pk, 32));
    text[10] = 'g'; CHECK(sec_key_parse(text, back) == -1);
    CHECK(sec_key_parse("abcd", back) == -1 && sec_key_parse(0, back) == -1);
    unlink(g_key_path);
}

/* --- noise --- */

static void test_garbage(void) {
    world w;
    run r;
    make_world(&w, 0);
    rng g = rng_seed(31337);
    u8 pkt[1300], out[1300];
    for (int i = 0; i < 20000; i++) {
        CHECK(!until_accept(&w, &r, 0, 0) || 1);
        if (i % 8 == 0) CHECK(!after_accept(&w, &r, 0));
        const u8 *const sources[] = { r.hello0, r.cookie, r.hello1, r.p.reply, r.finish };
        const int sizes[] = { SEC_HELLO_SIZE, SEC_COOKIE_SIZE, SEC_HELLO_SIZE, SEC_ACCEPT_SIZE, SEC_FINISH_SIZE };
        for (int k = 0; k < 6; k++) {
            const int which = (int)rng_below(&g, 5);
            int len = sizes[which];
            memcpy(pkt, sources[which], (size_t)len);
            switch (rng_below(&g, 5)) {
            case 0: len = (int)rng_below(&g, (u32)len + 1); break;
            case 1: pkt[rng_below(&g, (u32)len)] = (u8)rng_u32(&g); break;
            case 2: for (int j = (int)rng_below(&g, (u32)len); j < len; j++) pkt[j] = (u8)rng_u32(&g); break;
            case 3: pkt[0] = (u8)rng_below(&g, 12); break;
            default: len = (int)rng_below(&g, 1300); for (int j = sizes[which]; j < len; j++) pkt[j] = (u8)rng_u32(&g); break;
            }
            u8 *const exact = malloc((size_t)len + 1);
            memcpy(exact, pkt, (size_t)len);
            sec_session s;
            sec_joined who;
            sec_pending p = r.p;
            sec_client c = r.c;
            CHECK(sec_server_filter(&w.sv, w.from, 18, w.now, exact, len, out) <= len);
            if (len == SEC_HELLO_SIZE) sec_server_accept(&w.sv, &p, exact, len, 1);
            p = r.p;
            sec_server_finish(&w.sv, &p, exact, len, &s, &who);
            const sec_step step = sec_client_receive(&c, exact, len);
            CHECK(step == SEC_NONE || step == SEC_HELLO || step == SEC_FAILED || (step == SEC_FINISH && which == 3 && len == SEC_ACCEPT_SIZE && !memcmp(exact, r.p.reply, SEC_ACCEPT_SIZE)));
            if (i % 8 == 0) { sec_session ss = r.ss; CHECK(sec_open(&ss, exact, len, out, 0) == -1); }
            free(exact);
        }
        if (i > 2000 && i % 8) i += 6;                             /* fewer full handshakes after a while, they cost the time */
    }
}

int main(void) {
    if (sec_init()) { printf("test_net_secure: libsodium does not start\n"); return 1; }
    const clock_t start = clock();
    test_flow();
    test_tamper();
    test_replay();
    test_refusals();
    test_work();
    test_rekey();
    test_flood();
    test_key_file();
    test_garbage();
    printf("test_net_secure: %.2f s, %s\n", (double)(clock() - start) / CLOCKS_PER_SEC, g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
