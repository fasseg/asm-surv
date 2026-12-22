/* See docs/net_protocol.md. In short: the server answers a stranger with a cookie and nothing else; then both sides
 * exchange fresh X25519 keys, sign the whole conversation so far with their Ed25519 identities (server first, so the
 * client only shows its own to the right server), and derive one key chain per direction for XChaCha20-Poly1305. */
#include "net/secure.h"
#include <errno.h>
#include <fcntl.h>
#include <sodium.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define PROTOCOL "asm-surv/1 SIGMA-I XX X25519 Ed25519 XChaCha20-Poly1305 SHA-512"
static const u8 magic[4] = { 'A', 'S', 'R', 'V' };

/* Where things are in the handshake packets */
enum { H_MAGIC = 1, H_VERSION = 5, H_ID = 7, H_APP = 15, H_EPHEMERAL = 47, H_CORE = 79, H_HAS_COOKIE = 79, H_COOKIE = 80, H_PAD = 100 };
enum { C_ID = 1, C_FLAGS = 9, C_WORK = 10, C_COOKIE = 11 };
enum { R_ID = 1, R_REASON = 9, R_VERSION = 10 };
enum { A_ID = 1, A_EPHEMERAL = 9, A_SEALED = 41, A_PLAIN = SEC_KEY + SEC_SIGNATURE + 4 + 1 + 1 + SEC_SALT };
enum { F_ID = 1, F_SEALED = 5, F_PLAIN = SEC_KEY + SEC_SIGNATURE + 32 + 1 + 8 };
_Static_assert(A_SEALED + A_PLAIN + SEC_TAG == SEC_ACCEPT_SIZE && F_SEALED + F_PLAIN + SEC_TAG == SEC_FINISH_SIZE && C_COOKIE + SEC_COOKIE == SEC_COOKIE_SIZE, "packet sizes");
_Static_assert(SEC_TAG == crypto_aead_xchacha20poly1305_ietf_ABYTES && SEC_SIGNATURE == crypto_sign_BYTES && SEC_SALT == crypto_pwhash_SALTBYTES, "libsodium sizes");
enum { CLIENT_HELLO, CLIENT_WORK, CLIENT_PASSWORD, CLIENT_FINISH, CLIENT_DONE, CLIENT_FAILED };

static void (*g_random)(void *buf, size_t n);

int sec_init(void) { return sodium_init() < 0 ? -1 : 0; }
void sec_random(void *buf, size_t n) { if (g_random) g_random(buf, n); else randombytes_buf(buf, n); }
void sec_random_hook(void (*fn)(void *buf, size_t n)) { g_random = fn; }
void sec_wipe(void *p, size_t n) { sodium_memzero(p, n); }
u64 sec_hash64(const u8 key[16], const void *data, size_t n) { u64 out; crypto_shorthash((u8 *)&out, data, n, key); return out; }

const char *net_reason_text(int reason) {
    static const char *const text[NET_REASONS] = {
        "ok", "no answer", "the other side left", "kicked", "the server is shutting down", "the server is full", "too many connections from your address",
        "the server runs another version", "the server has other game data", "wrong password", "the server asks for proof of work", "banned",
        "the server's key is not the one remembered", "broken data from the other side", "the name was not found" };
    return reason >= 0 && reason < NET_REASONS ? text[reason] : "unknown";
}

static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 get32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void put64(u8 *p, u64 v) { put32(p, (u32)v); put32(p + 4, (u32)(v >> 32)); }
static u64 get64(const u8 *p) { return get32(p) | (u64)get32(p + 4) << 32; }

/* --- identity --- */

void sec_identity_from_seed(sec_identity *id, const u8 seed[32]) { crypto_sign_seed_keypair(id->pk, id->sk, seed); }
void sec_identity_make(sec_identity *id) {
    u8 seed[32];
    sec_random(seed, sizeof seed);
    sec_identity_from_seed(id, seed);
    sec_wipe(seed, sizeof seed);
}

void sec_key_text(const u8 pk[SEC_KEY], char out[65]) { sodium_bin2hex(out, 65, pk, SEC_KEY); }
int sec_key_parse(const char *text, u8 pk[SEC_KEY]) {
    size_t n = 0;
    return text && strlen(text) == 64 && !sodium_hex2bin(pk, SEC_KEY, text, 64, 0, &n, 0) && n == SEC_KEY ? 0 : -1;
}

static const char key_magic[8] = { 'A', 'S', 'R', 'V', 'K', 'E', 'Y', '1' };
enum { KEY_FILE = 8 + 32 };

static int read_key(sec_identity *id, const char *path) {
    u8 data[KEY_FILE];
    struct stat st;
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return errno == ENOENT ? 1 : -1;
    int bad = fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size != KEY_FILE;
    if (!bad && (st.st_mode & 077)) { log_msg("net: %s can be read by others. Not using it; run: chmod 600 %s", path, path); bad = 1; }
    bad = bad || read(fd, data, sizeof data) != KEY_FILE || memcmp(data, key_magic, 8);
    close(fd);
    if (!bad) sec_identity_from_seed(id, data + 8);
    sec_wipe(data, sizeof data);
    return bad ? -1 : 0;
}

int sec_identity_load(sec_identity *id, const char *path, int create) {
    char temp[4096];
    u8 data[KEY_FILE], tag[8];
    int state = read_key(id, path);
    if (state <= 0 || !create) return state ? -1 : 0;
    /* Written under another name that nobody else can open, then given its real name in one step that fails if the
     * name exists by now: there is never a half-written or a world-readable key file, and none is overwritten. */
    randombytes_buf(tag, sizeof tag);
    if (snprintf(temp, sizeof temp, "%s.%02x%02x%02x%02x%02x%02x%02x%02x.tmp", path, tag[0], tag[1], tag[2], tag[3], tag[4], tag[5], tag[6], tag[7]) >= (int)sizeof temp) return -1;
    const int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) { log_msg("net: can't create %s", temp); return -1; }
    memcpy(data, key_magic, 8);
    sec_random(data + 8, 32);
    int bad = fchmod(fd, 0600) || write(fd, data, sizeof data) != KEY_FILE || fsync(fd);
    bad = close(fd) || bad;
    if (!bad) sec_identity_from_seed(id, data + 8);
    sec_wipe(data, sizeof data);
    if (!bad && link(temp, path)) bad = errno == EEXIST ? 2 : (renameat2(AT_FDCWD, temp, AT_FDCWD, path, RENAME_NOREPLACE) ? (errno == EEXIST ? 2 : 1) : 0);
    unlink(temp);
    if (bad == 2) state = read_key(id, path);       /* somebody was faster: theirs counts */
    else state = bad ? -1 : 0;
    if (state) { log_msg("net: can't write the key file %s", path); sec_wipe(id, sizeof *id); return -1; }
    snprintf(temp, sizeof temp, "%s", path);
    char *const slash = strrchr(temp, '/');
    if (!slash) strcpy(temp, "."); else slash[slash == temp] = 0;
    const int dir = open(temp, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir >= 0) { fsync(dir); close(dir); }
    return 0;
}

/* label and data in one piece, so that a signature made for one purpose is none for another */
static size_t labelled(u8 *out, size_t cap, const char *label, const void *data, size_t n) {
    const size_t l = strlen(label) + 1;
    if (l + n > cap) die("net: signed data too long");
    memcpy(out, label, l);
    memcpy(out + l, data, n);
    return l + n;
}

void sec_sign(const sec_identity *id, const char *label, const void *data, size_t n, u8 sig[SEC_SIGNATURE]) {
    u8 buf[64 + 512];
    crypto_sign_detached(sig, 0, buf, labelled(buf, sizeof buf, label, data, n), id->sk);
}

int sec_verify(const u8 pk[SEC_KEY], const char *label, const void *data, size_t n, const u8 sig[SEC_SIGNATURE]) {
    u8 buf[64 + 512];
    if (strlen(label) + 1 + n > sizeof buf) return 0;
    return !crypto_sign_verify_detached(sig, buf, labelled(buf, sizeof buf, label, data, n), pk);
}

int sec_password_key(u8 key[32], const char *password, const u8 salt[SEC_SALT]) {
    return crypto_pwhash(key, 32, password, strlen(password), salt, crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE, crypto_pwhash_ALG_ARGON2ID13) ? -1 : 0;
}

static int work_zero_bits(const u8 cookie[SEC_COOKIE], const u8 pk[SEC_KEY], u64 nonce) {
    static const char label[] = "asm-surv/1 work";
    u8 in[sizeof label + SEC_COOKIE + SEC_KEY + 8], out[32];
    memcpy(in, label, sizeof label);
    memcpy(in + sizeof label, cookie, SEC_COOKIE);
    memcpy(in + sizeof label + SEC_COOKIE, pk, SEC_KEY);
    put64(in + sizeof label + SEC_COOKIE + SEC_KEY, nonce);
    crypto_generichash(out, sizeof out, in, sizeof in, 0, 0);
    int bits = 0;
    for (size_t i = 0; i < sizeof out; i++) {
        if (!out[i]) { bits += 8; continue; }
        return bits + __builtin_clz(out[i]) - 24;
    }
    return bits;
}
int sec_work_check(const u8 cookie[SEC_COOKIE], const u8 pk[SEC_KEY], int bits, u64 nonce) { return bits <= 0 || work_zero_bits(cookie, pk, nonce) >= bits; }
int sec_work_solve(const u8 cookie[SEC_COOKIE], const u8 pk[SEC_KEY], int bits, u64 tries, u64 *nonce) {
    u64 n;
    sec_random(&n, sizeof n);
    for (u64 i = 0; i < tries; i++, n++) if (sec_work_check(cookie, pk, bits, n)) { *nonce = n; return 1; }
    return 0;
}

/* --- key schedule --- */

static void mix(u8 h[64], const u8 *data, size_t n) {
    crypto_hash_sha512_state st;
    crypto_hash_sha512_init(&st);
    crypto_hash_sha512_update(&st, h, 64);
    crypto_hash_sha512_update(&st, data, n);
    crypto_hash_sha512_final(&st, h);
}

/* HKDF-Expand with the label and, where given, the conversation so far */
static void expand(u8 *out, size_t n, const u8 prk[64], const char *label, const u8 *h) {
    char info[64 + 64];
    const size_t l = strlen(label) + 1;
    memcpy(info, label, l);
    if (h) memcpy(info + l, h, 64);
    if (crypto_kdf_hkdf_sha512_expand(out, n, info, l + (h ? 64 : 0), prk)) die("net: key derivation failed");
}

static void start_hash(u8 h[64], const u8 *hello) {
    crypto_hash_sha512(h, (const u8 *)PROTOCOL, sizeof PROTOCOL);
    mix(h, hello, H_CORE);
}

/* After both fresh public keys are known: the secret both sides share, and one key per direction for the rest of the handshake */
static int handshake_keys(u8 prk[64], u8 to_client[32], u8 to_server[32], const u8 h[64], const u8 own_secret[32], const u8 their_public[32]) {
    u8 shared[32], salt[64];
    if (crypto_scalarmult(shared, own_secret, their_public)) return -1;       /* a point of small order: the secret would be all zero */
    crypto_hash_sha512(salt, (const u8 *)PROTOCOL, sizeof PROTOCOL);
    crypto_kdf_hkdf_sha512_extract(prk, salt, sizeof salt, shared, sizeof shared);
    expand(to_client, 32, prk, "asm-surv/1 handshake to client", h);
    expand(to_server, 32, prk, "asm-surv/1 handshake to server", h);
    sec_wipe(shared, sizeof shared);
    return 0;
}

static const u8 zero_nonce[crypto_aead_xchacha20poly1305_ietf_NPUBBYTES];   /* each handshake key seals exactly one message */

static void seal_once(u8 *out, const u8 *plain, size_t n, const u8 h[64], const u8 key[32]) {
    unsigned long long len;
    crypto_aead_xchacha20poly1305_ietf_encrypt(out, &len, plain, n, h, 64, 0, zero_nonce, key);
}
static int open_once(u8 *plain, const u8 *sealed, size_t n, const u8 h[64], const u8 key[32]) {
    unsigned long long len;
    return crypto_aead_xchacha20poly1305_ietf_decrypt(plain, &len, 0, sealed, n, h, 64, zero_nonce, key) ? -1 : 0;
}

static void password_proof(u8 out[32], const u8 pw_key[32], const u8 h[64]) {
    static const char label[] = "asm-surv/1 password";
    u8 in[sizeof label + 64];
    memcpy(in, label, sizeof label);
    memcpy(in + sizeof label, h, 64);
    crypto_generichash(out, 32, in, sizeof in, pw_key, 32);
}

static void session_from(sec_session *s, int server, const u8 prk[64], const u8 h[64], u32 peer_id) {
    u8 c2s[64], s2c[64];
    expand(c2s, 64, prk, "asm-surv/1 data to server", h);
    expand(s2c, 64, prk, "asm-surv/1 data to client", h);
    sec_session_start(s, server, c2s, s2c, peer_id);
    sec_wipe(c2s, sizeof c2s); sec_wipe(s2c, sizeof s2c);
}

/* --- packets of an established connection --- */

static void key_of(u8 key[32], const u8 secret[64]) { expand(key, 32, secret, "asm-surv/1 key", 0); }
static void next_secret(u8 out[64], const u8 secret[64]) { u8 next[64]; expand(next, 64, secret, "asm-surv/1 next", 0); memcpy(out, next, 64); sec_wipe(next, 64); }

void sec_session_start(sec_session *s, int server, const u8 c2s[64], const u8 s2c[64], u32 peer_id) {
    memset(s, 0, sizeof *s);
    s->server = server != 0;
    s->peer_id = peer_id;
    memcpy(s->tx_secret, server ? s2c : c2s, 64);
    memcpy(s->rx_secret, server ? c2s : s2c, 64);
    key_of(s->tx_key, s->tx_secret);
    key_of(s->rx_key, s->rx_secret);
}

/* A packet number is used once per key and direction, so no nonce repeats. Direction and key count are in it as well. */
static void nonce_of(u8 nonce[24], int to_client, u32 gen, u64 pn) {
    memset(nonce, 0, 24);
    nonce[0] = (u8)to_client;
    put32(nonce + 8, gen);
    put64(nonce + 16, pn);
}

int sec_seal(sec_session *s, const u8 *plain, int n, u8 *out, u64 *pn) {
    u8 nonce[24];
    unsigned long long len;
    if (n < 0 || n > SEC_MAX_PLAIN) return -1;
    out[0] = (u8)(SEC_PKT_DATA | (s->tx_gen & 1) << 4);
    put32(out + 1, s->peer_id);
    put32(out + 5, (u32)s->tx_pn);
    nonce_of(nonce, s->server, s->tx_gen, s->tx_pn);
    crypto_aead_xchacha20poly1305_ietf_encrypt(out + SEC_HEADER, &len, plain, (size_t)n, out, SEC_HEADER, 0, nonce, s->tx_key);
    if (pn) *pn = s->tx_pn;
    s->tx_pn++;
    return n + SEC_OVERHEAD;
}

void sec_rekey(sec_session *s) {
    next_secret(s->tx_secret, s->tx_secret);
    key_of(s->tx_key, s->tx_secret);
    s->tx_gen++;
    s->tx_gen_first = s->tx_pn;
}

int sec_received(const sec_session *s, u64 pn) {
    return s->rx_any && pn <= s->rx_max && s->rx_max - pn < SEC_REPLAY && (s->rx_seen[pn / 64 % (SEC_REPLAY / 64)] >> (pn % 64) & 1);
}

int sec_open(sec_session *s, const u8 *pkt, int len, u8 *plain, u64 *pn) {
    if (len < SEC_OVERHEAD || len > 1200 || (pkt[0] & 0xef) != SEC_PKT_DATA) return -1;
    /* The header carries the low half of the number; the rest is whatever lies closest to what we expect next */
    const u64 expected = s->rx_any ? s->rx_max + 1 : 0, half = 1ull << 31;
    u64 full = (expected & ~0xffffffffull) | get32(pkt + 5);
    if (expected >= half && full <= expected - half) full += 2 * half;
    else if (full > expected + half && full >= 2 * half) full -= 2 * half;
    if (s->rx_any && full <= s->rx_max && (s->rx_max - full >= SEC_REPLAY || sec_received(s, full))) { s->replayed++; return -1; }

    const int phase = pkt[0] >> 4 & 1, newer = !s->rx_any || full > s->rx_max;
    const u8 *key = s->rx_key;
    u32 gen = s->rx_gen;
    int moved = 0;
    if (phase != (int)(s->rx_gen & 1)) {
        if (newer) {
            /* The sender's key has moved on, or somebody flipped the bit: the tag will tell */
            if (!s->rx_has_next) { next_secret(s->rx_next_secret, s->rx_secret); key_of(s->rx_next_key, s->rx_next_secret); s->rx_has_next = 1; }
            key = s->rx_next_key; gen++; moved = 1;
        } else if (s->rx_has_old) { key = s->rx_old_key; gen--; }
        else { s->forged++; return -1; }
    }
    u8 nonce[24];
    unsigned long long n;
    nonce_of(nonce, !s->server, gen, full);
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(plain, &n, 0, pkt + SEC_HEADER, (size_t)(len - SEC_HEADER), pkt, SEC_HEADER, nonce, key)) { s->forged++; return -1; }

    /* Only now, with the packet proven genuine, does anything change */
    if (moved) {
        memcpy(s->rx_old_key, s->rx_key, 32); s->rx_has_old = 1;
        memcpy(s->rx_key, s->rx_next_key, 32); memcpy(s->rx_secret, s->rx_next_secret, 64);
        sec_wipe(s->rx_next_key, 32); sec_wipe(s->rx_next_secret, 64); s->rx_has_next = 0;
        s->rx_gen++; s->rx_gen_first = full; s->rekeys++;
    }
    if (newer) {
        if (!s->rx_any || full - s->rx_max >= SEC_REPLAY) memset(s->rx_seen, 0, sizeof s->rx_seen);
        else for (u64 i = s->rx_max + 1; i < full; i++) s->rx_seen[i / 64 % (SEC_REPLAY / 64)] &= ~(1ull << (i % 64));
        s->rx_max = full; s->rx_any = 1;
    }
    s->rx_seen[full / 64 % (SEC_REPLAY / 64)] |= 1ull << (full % 64);
    /* Everything the old key sealed now lies behind the replay window */
    if (s->rx_has_old && s->rx_max >= s->rx_gen_first + SEC_REPLAY) { sec_wipe(s->rx_old_key, 32); s->rx_has_old = 0; }
    if (pn) *pn = full;
    return (int)n;
}

/* --- server --- */

void sec_server_init(sec_server *sv, const sec_identity *id, const u8 app_hash[SEC_APP_HASH]) {
    memset(sv, 0, sizeof *sv);
    sv->id = *id;
    memcpy(sv->app_hash, app_hash, SEC_APP_HASH);
    sec_random(sv->cookie_key, sizeof sv->cookie_key);
}

int sec_server_password(sec_server *sv, const char *password) {
    sv->has_password = 0;
    if (!password || !*password) return 0;
    sec_random(sv->pw_salt, sizeof sv->pw_salt);
    if (sec_password_key(sv->pw_key, password, sv->pw_salt)) return -1;
    sv->has_password = 1;
    return 0;
}


/* Proves that the sender of a hello can receive at the address it claims, without the server remembering anything */
static void cookie_make(const sec_server *sv, u8 cookie[SEC_COOKIE], u32 time, const u8 *from, size_t from_len, const u8 *hello) {
    static const char label[] = "asm-surv/1 cookie";
    u8 in[sizeof label + 4 + 32 + 8 + 32] = { 0 };
    if (from_len > 32) from_len = 32;
    memcpy(in, label, sizeof label);
    put32(in + sizeof label, time);
    memcpy(in + sizeof label + 4, from, from_len);
    memcpy(in + sizeof label + 36, hello + H_ID, 8);
    memcpy(in + sizeof label + 44, hello + H_EPHEMERAL, 32);
    put32(cookie, time);
    crypto_generichash(cookie + 4, SEC_COOKIE - 4, in, sizeof in, sv->cookie_key, sizeof sv->cookie_key);
}

static int hello_shape(const u8 *pkt, int len) {
    if (len != SEC_HELLO_SIZE || pkt[0] != SEC_PKT_HELLO || memcmp(pkt + H_MAGIC, magic, 4) || pkt[H_HAS_COOKIE] > 1) return -1;
    u8 rest = 0;
    for (int i = H_PAD; i < SEC_HELLO_SIZE; i++) rest |= pkt[i];
    return rest ? -1 : 0;
}

int sec_server_filter(const sec_server *sv, const u8 *from, size_t from_len, u32 now_seconds, const u8 *pkt, int len, u8 *reply) {
    if (hello_shape(pkt, len)) return -1;
    const u32 version = (u32)pkt[H_VERSION] | (u32)pkt[H_VERSION + 1] << 8;
    const int wrong = version != SEC_VERSION ? NET_VERSION : memcmp(pkt + H_APP, sv->app_hash, SEC_APP_HASH) ? NET_CONTENT : 0;
    if (wrong) return sec_server_refuse(pkt, wrong, reply);
    u8 cookie[SEC_COOKIE];
    if (pkt[H_HAS_COOKIE]) {
        const u32 made = get32(pkt + H_COOKIE);
        cookie_make(sv, cookie, made, from, from_len, pkt);
        if (now_seconds - made <= SEC_COOKIE_LIFE && !sodium_memcmp(cookie, pkt + H_COOKIE, SEC_COOKIE)) return 0;
    }
    cookie_make(sv, reply + C_COOKIE, now_seconds, from, from_len, pkt);
    reply[0] = SEC_PKT_COOKIE;
    memcpy(reply + C_ID, pkt + H_ID, 8);
    reply[C_FLAGS] = pkt[H_HAS_COOKIE];        /* 1: the cookie you sent is no good (any more) */
    reply[C_WORK] = atomic_load_explicit(&sv->work_bits, memory_order_relaxed);
    return SEC_COOKIE_SIZE;
}

int sec_server_refuse(const u8 *hello, int reason, u8 *reply) {
    reply[0] = SEC_PKT_REFUSE;
    memcpy(reply + R_ID, hello + H_ID, 8);
    reply[R_REASON] = (u8)reason;
    reply[R_VERSION] = (u8)SEC_VERSION; reply[R_VERSION + 1] = (u8)(SEC_VERSION >> 8);
    return SEC_REFUSE_SIZE;
}

/* What the signatures cover: the conversation so far and everything sent next to the signature */
static size_t server_signed(u8 *out, const u8 h[64], const u8 *plain) {
    memcpy(out, h, 64);
    memcpy(out + 64, plain, SEC_KEY);
    memcpy(out + 64 + SEC_KEY, plain + SEC_KEY + SEC_SIGNATURE, A_PLAIN - SEC_KEY - SEC_SIGNATURE);
    return 64 + A_PLAIN - SEC_SIGNATURE;
}
static size_t client_signed(u8 *out, const u8 h[64], const u8 *plain) {
    memcpy(out, h, 64);
    memcpy(out + 64, plain, SEC_KEY);
    memcpy(out + 64 + SEC_KEY, plain + SEC_KEY + SEC_SIGNATURE, F_PLAIN - SEC_KEY - SEC_SIGNATURE);
    return 64 + F_PLAIN - SEC_SIGNATURE;
}
#define SERVER_LABEL "asm-surv/1 server signature"
#define CLIENT_LABEL "asm-surv/1 client signature"

int sec_server_accept(const sec_server *sv, sec_pending *p, const u8 *hello, int len, u32 id) {
    u8 e_sk[32], to_client[32], plain[A_PLAIN], covered[64 + A_PLAIN];
    if (hello_shape(hello, len)) return -1;
    memset(p, 0, sizeof *p);
    memcpy(p->hello_id, hello + H_ID, 8);
    memcpy(p->cookie, hello + H_COOKIE, SEC_COOKIE);
    p->id = id;
    p->work_bits = atomic_load_explicit(&sv->work_bits, memory_order_relaxed);

    u8 *const out = p->reply;
    out[0] = SEC_PKT_ACCEPT;
    memcpy(out + A_ID, p->hello_id, 8);
    sec_random(e_sk, sizeof e_sk);
    crypto_scalarmult_base(out + A_EPHEMERAL, e_sk);
    start_hash(p->h, hello);
    mix(p->h, out, A_SEALED);
    const int bad = handshake_keys(p->prk, to_client, p->key, p->h, e_sk, hello + H_EPHEMERAL);
    sec_wipe(e_sk, sizeof e_sk);
    if (bad) { sec_wipe(p, sizeof *p); return -1; }

    u8 *const rest = plain + SEC_KEY + SEC_SIGNATURE;
    memcpy(plain, sv->id.pk, SEC_KEY);
    put32(rest, id);
    rest[4] = sv->has_password;
    rest[5] = p->work_bits;
    if (sv->has_password) memcpy(rest + 6, sv->pw_salt, SEC_SALT); else memset(rest + 6, 0, SEC_SALT);
    sec_sign(&sv->id, SERVER_LABEL, covered, server_signed(covered, p->h, plain), plain + SEC_KEY);
    seal_once(out + A_SEALED, plain, sizeof plain, p->h, to_client);
    mix(p->h, out + A_SEALED, A_PLAIN + SEC_TAG);
    sec_wipe(to_client, sizeof to_client);
    return 0;
}

int sec_server_finish(const sec_server *sv, sec_pending *p, const u8 *pkt, int len, sec_session *s, sec_joined *who) {
    u8 h[64], plain[F_PLAIN], covered[64 + F_PLAIN], proof[32];
    if (len != SEC_FINISH_SIZE || pkt[0] != SEC_PKT_FINISH || get32(pkt + F_ID) != p->id) return -1;
    memcpy(h, p->h, 64);
    mix(h, pkt, F_SEALED);
    if (open_once(plain, pkt + F_SEALED, F_PLAIN + SEC_TAG, h, p->key)) return -1;
    if (!sec_verify(plain, CLIENT_LABEL, covered, client_signed(covered, h, plain), plain + SEC_KEY)) return -1;
    const u8 *const rest = plain + SEC_KEY + SEC_SIGNATURE;
    memcpy(who->key, plain, SEC_KEY);
    who->password_ok = 1;
    if (sv->has_password) { password_proof(proof, sv->pw_key, h); who->password_ok = !sodium_memcmp(proof, rest, 32); }
    who->work_ok = !p->work_bits || ((rest[32] & 1) && sec_work_check(p->cookie, who->key, p->work_bits, get64(rest + 33)));
    mix(h, pkt + F_SEALED, F_PLAIN + SEC_TAG);
    u32 client_id;
    memcpy(&client_id, p->hello_id, 4);
    session_from(s, 1, p->prk, h, client_id);
    sec_wipe(p->prk, sizeof p->prk); sec_wipe(p->key, sizeof p->key); sec_wipe(plain, sizeof plain);
    return 0;
}

/* --- client --- */

void sec_client_start(sec_client *c, const sec_identity *id, const u8 app_hash[SEC_APP_HASH], const u8 *pinned, int do_work) {
    memset(c, 0, sizeof *c);
    c->id = id;
    c->do_work = do_work != 0;
    memcpy(c->app_hash, app_hash, SEC_APP_HASH);
    if (pinned) { memcpy(c->pinned, pinned, SEC_KEY); c->has_pin = 1; }
    sec_random(c->hello_id, sizeof c->hello_id);
    sec_random(c->e_sk, sizeof c->e_sk);
    crypto_scalarmult_base(c->e_pk, c->e_sk);
}

int sec_client_hello(const sec_client *c, u8 out[SEC_HELLO_SIZE]) {
    memset(out, 0, SEC_HELLO_SIZE);
    out[0] = SEC_PKT_HELLO;
    memcpy(out + H_MAGIC, magic, 4);
    out[H_VERSION] = (u8)SEC_VERSION; out[H_VERSION + 1] = (u8)(SEC_VERSION >> 8);
    memcpy(out + H_ID, c->hello_id, 8);
    memcpy(out + H_APP, c->app_hash, SEC_APP_HASH);
    memcpy(out + H_EPHEMERAL, c->e_pk, 32);
    out[H_HAS_COOKIE] = c->has_cookie;
    if (c->has_cookie) memcpy(out + H_COOKIE, c->cookie, SEC_COOKIE);
    return SEC_HELLO_SIZE;
}

static sec_step fail(sec_client *c, int reason) {
    c->state = CLIENT_FAILED;
    c->reason = (u8)reason;
    sec_wipe(c->e_sk, sizeof c->e_sk); sec_wipe(c->prk, sizeof c->prk); sec_wipe(c->key, sizeof c->key); sec_wipe(c->pw_key, sizeof c->pw_key);
    return SEC_FAILED;
}

static sec_step got_accept(sec_client *c, const u8 *pkt) {
    u8 hello[SEC_HELLO_SIZE], h[64], prk[64], to_client[32], to_server[32], plain[A_PLAIN], covered[64 + A_PLAIN];
    sec_client_hello(c, hello);
    start_hash(h, hello);
    mix(h, pkt, A_SEALED);
    if (handshake_keys(prk, to_client, to_server, h, c->e_sk, pkt + A_EPHEMERAL)) return SEC_NONE;
    const int forged = open_once(plain, pkt + A_SEALED, A_PLAIN + SEC_TAG, h, to_client) || !sec_verify(plain, SERVER_LABEL, covered, server_signed(covered, h, plain), plain + SEC_KEY);
    sec_wipe(to_client, sizeof to_client);
    if (forged) { sec_wipe(prk, sizeof prk); sec_wipe(to_server, sizeof to_server); return SEC_NONE; }
    /* Whoever sent this holds the key it names. Is it the one we came for? Before that is settled the server learns nothing about us. */
    if (c->has_pin && sodium_memcmp(c->pinned, plain, SEC_KEY)) { sec_wipe(prk, sizeof prk); sec_wipe(to_server, sizeof to_server); return fail(c, NET_KEY_CHANGED); }
    const u8 *const rest = plain + SEC_KEY + SEC_SIGNATURE;
    memcpy(c->server_key, plain, SEC_KEY);
    c->server_id = get32(rest);
    c->need_password = rest[4] & 1;
    c->work_bits = rest[5];
    memcpy(c->pw_salt, rest + 6, SEC_SALT);
    mix(h, pkt + A_SEALED, A_PLAIN + SEC_TAG);
    memcpy(c->h, h, 64); memcpy(c->prk, prk, 64); memcpy(c->key, to_server, 32);
    sec_wipe(c->e_sk, sizeof c->e_sk); sec_wipe(prk, sizeof prk); sec_wipe(to_server, sizeof to_server);
    c->state = c->need_password ? CLIENT_PASSWORD : CLIENT_FINISH;
    return c->need_password ? SEC_PASSWORD : SEC_FINISH;
}

sec_step sec_client_receive(sec_client *c, const u8 *pkt, int len) {
    if (len < 1 + 8 || c->state == CLIENT_DONE || c->state == CLIENT_FAILED || memcmp(pkt + 1, c->hello_id, 8)) return SEC_NONE;
    switch (pkt[0]) {
    case SEC_PKT_COOKIE:
        /* Only the first cookie counts, unless the server says ours has gone stale. Never without end. */
        if (len != SEC_COOKIE_SIZE || c->state != CLIENT_HELLO || (c->has_cookie && !(pkt[C_FLAGS] & 1)) || c->cookies >= 4) return SEC_NONE;
        if (pkt[C_WORK] > SEC_WORK_MAX && c->do_work) return fail(c, NET_WORK);
        memcpy(c->cookie, pkt + C_COOKIE, SEC_COOKIE);
        c->has_cookie = 1; c->cookies++; c->has_work = 0;
        c->work_bits = pkt[C_WORK];
        if (c->do_work && c->work_bits) { c->state = CLIENT_WORK; return SEC_WORK; }
        return SEC_HELLO;
    case SEC_PKT_REFUSE:
        /* Not signed: anybody on the path could have sent it. It can only end an attempt that the same somebody could also just block. */
        if (len != SEC_REFUSE_SIZE || c->state != CLIENT_HELLO) return SEC_NONE;
        if (pkt[R_REASON] != NET_VERSION && pkt[R_REASON] != NET_CONTENT && pkt[R_REASON] != NET_FULL && pkt[R_REASON] != NET_BUSY) return SEC_NONE;
        c->server_version = (u16)(pkt[R_VERSION] | pkt[R_VERSION + 1] << 8);
        return fail(c, pkt[R_REASON]);
    case SEC_PKT_ACCEPT:
        if (len != SEC_ACCEPT_SIZE || c->state != CLIENT_HELLO || !c->has_cookie) return SEC_NONE;
        return got_accept(c, pkt);
    default: return SEC_NONE;
    }
}

void sec_client_work(sec_client *c, u64 nonce) {
    if (c->state != CLIENT_WORK) return;
    c->work_nonce = nonce; c->has_work = 1;
    c->state = CLIENT_HELLO;
}

void sec_client_password(sec_client *c, const u8 key[32]) {
    if (c->state != CLIENT_PASSWORD) return;
    memcpy(c->pw_key, key, 32); c->has_pw_key = 1;
    c->state = CLIENT_FINISH;
}

int sec_client_finish(sec_client *c, u8 out[SEC_FINISH_SIZE], sec_session *s) {
    u8 h[64], plain[F_PLAIN], covered[64 + F_PLAIN];
    if (c->state != CLIENT_FINISH) return -1;
    out[0] = SEC_PKT_FINISH;
    put32(out + F_ID, c->server_id);
    memcpy(h, c->h, 64);
    mix(h, out, F_SEALED);
    u8 *const rest = plain + SEC_KEY + SEC_SIGNATURE;
    memcpy(plain, c->id->pk, SEC_KEY);
    if (c->need_password && c->has_pw_key) password_proof(rest, c->pw_key, h); else memset(rest, 0, 32);
    rest[32] = c->has_work;
    put64(rest + 33, c->has_work ? c->work_nonce : 0);
    sec_sign(c->id, CLIENT_LABEL, covered, client_signed(covered, h, plain), plain + SEC_KEY);
    seal_once(out + F_SEALED, plain, sizeof plain, h, c->key);
    mix(h, out + F_SEALED, F_PLAIN + SEC_TAG);
    session_from(s, 0, c->prk, h, c->server_id);
    sec_wipe(c->prk, sizeof c->prk); sec_wipe(c->key, sizeof c->key); sec_wipe(c->pw_key, sizeof c->pw_key); sec_wipe(plain, sizeof plain);
    c->state = CLIENT_DONE;
    return SEC_FINISH_SIZE;
}
