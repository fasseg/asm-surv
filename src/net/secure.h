/* Who is on the other end, and packets nobody else can read, change or replay. All cryptography is libsodium's.
 * The design, every message and the reasons are written down in docs/net_protocol.md; keep both in step.
 * Nothing here touches a socket or a clock: bytes in, bytes out, so every step can be tested and fuzzed. */
#pragma once
#include "core/base.h"

enum {
    SEC_VERSION = 1,               /* of the wire format. Changes whenever a byte of it changes */
    SEC_KEY = 32, SEC_SIGNATURE = 64, SEC_APP_HASH = 32, SEC_SALT = 16, SEC_COOKIE = 20,
    SEC_HELLO_SIZE = 1200,         /* padded so that no answer is ever larger, and to prove the path carries full packets */
    SEC_COOKIE_SIZE = 31, SEC_REFUSE_SIZE = 12, SEC_ACCEPT_SIZE = 175, SEC_FINISH_SIZE = 158,
    SEC_HEADER = 9, SEC_TAG = 16, SEC_OVERHEAD = SEC_HEADER + SEC_TAG,
    SEC_MAX_PLAIN = 1200 - SEC_OVERHEAD,
    SEC_REPLAY = 1024,             /* packets behind the newest that may still arrive */
    SEC_COOKIE_LIFE = 60,          /* seconds. Has to cover the client's proof of work */
    SEC_WORK_MAX = 24,             /* bits of work a client agrees to do: about 3 s on one core (5 million tries a second measured); more would not fit a cookie's life on slow machines */
};

/* The low four bits of every packet's first byte */
enum { SEC_PKT_HELLO = 1, SEC_PKT_COOKIE, SEC_PKT_REFUSE, SEC_PKT_ACCEPT, SEC_PKT_FINISH, SEC_PKT_DATA, SEC_PKT_QUERY, SEC_PKT_INFO };

/* Why a connection did not start or ended. Shared by all layers. */
typedef enum net_reason {
    NET_OK, NET_TIMEOUT, NET_CLOSED, NET_KICKED, NET_SHUTDOWN, NET_FULL, NET_BUSY, NET_VERSION, NET_CONTENT, NET_PASSWORD, NET_WORK, NET_BANNED,
    NET_KEY_CHANGED, NET_PROTOCOL, NET_LOOKUP, NET_REASONS
} net_reason;
const char *net_reason_text(int reason);

int sec_init(void);                                            /* once, before anything else. -1: no usable libsodium */
void sec_random(void *buf, size_t n);
void sec_random_hook(void (*fn)(void *buf, size_t n));         /* tests only: makes handshakes repeatable. 0 restores */
u64 sec_hash64(const u8 key[16], const void *data, size_t n);  /* keyed, for tables an attacker must not be able to aim at */
void sec_wipe(void *p, size_t n);

/* --- identity: an Ed25519 key pair. The public half is the player's or server's name for bans, rights and pinning --- */

typedef struct sec_identity { u8 pk[SEC_KEY], sk[64]; } sec_identity;
void sec_identity_make(sec_identity *id);
void sec_identity_from_seed(sec_identity *id, const u8 seed[32]);
int sec_identity_load(sec_identity *id, const char *path, int create);  /* 0 ok. Created with mode 0600 in one step; refused if others can read it */
void sec_key_text(const u8 pk[SEC_KEY], char out[65]);
int sec_key_parse(const char *text, u8 pk[SEC_KEY]);
/* For signed things outside the handshake. The label keeps one use from standing in for another. n <= 512 */
void sec_sign(const sec_identity *id, const char *label, const void *data, size_t n, u8 sig[SEC_SIGNATURE]);
int sec_verify(const u8 pk[SEC_KEY], const char *label, const void *data, size_t n, const u8 sig[SEC_SIGNATURE]); /* 1 = genuine */

/* Slow on purpose (Argon2id, 64 MiB): run it off the main thread */
int sec_password_key(u8 key[32], const char *password, const u8 salt[SEC_SALT]);
/* Proof of work: a number whose hash with the cookie and the key starts with `bits` zero bits */
int sec_work_solve(const u8 cookie[SEC_COOKIE], const u8 pk[SEC_KEY], int bits, u64 tries, u64 *nonce); /* 1 found */
int sec_work_check(const u8 cookie[SEC_COOKIE], const u8 pk[SEC_KEY], int bits, u64 nonce);

/* --- an established connection --- */

typedef struct sec_session {
    u8 tx_secret[64], rx_secret[64], rx_next_secret[64];
    u8 tx_key[32], rx_key[32], rx_old_key[32], rx_next_key[32];
    u32 tx_gen, rx_gen;            /* how often each direction's key has moved on */
    u8 server, rx_any, rx_has_old, rx_has_next;
    u32 peer_id;                   /* in the header of what we send, so that the receiver finds the connection */
    u64 tx_pn, tx_gen_first;       /* next packet number; the first one of the current key */
    u64 rx_max, rx_gen_first;
    u64 rx_seen[SEC_REPLAY / 64];
    u64 forged, replayed, rekeys;
} sec_session;

void sec_session_start(sec_session *s, int server, const u8 c2s[64], const u8 s2c[64], u32 peer_id);
int sec_seal(sec_session *s, const u8 *plain, int n, u8 *out, u64 *pn);       /* packet length (n + SEC_OVERHEAD), -1 too long */
int sec_open(sec_session *s, const u8 *pkt, int len, u8 *plain, u64 *pn);     /* plain length, -1 forged, replayed or too old */
void sec_rekey(sec_session *s);                                               /* our sending key moves on; the old one is gone for good */
int sec_received(const sec_session *s, u64 pn);                               /* within the last SEC_REPLAY */
static inline u32 sec_packet_id(const u8 *pkt) { u32 v; memcpy(&v, pkt + 1, 4); return v; }

/* --- server side of the handshake --- */

typedef struct sec_server {
    sec_identity id;
    u8 app_hash[SEC_APP_HASH], cookie_key[32];
    u8 has_password, pw_salt[SEC_SALT], pw_key[32];
    _Atomic u8 work_bits;          /* asked of unknown keys, 0 = none. Read by the socket thread */
} sec_server;
void sec_server_init(sec_server *sv, const sec_identity *id, const u8 app_hash[SEC_APP_HASH]);
int sec_server_password(sec_server *sv, const char *password);                /* 0 or "" = none */
/* First look at a packet from a stranger, without keeping anything. Safe on any thread.
 * Returns 0 = a hello with a valid cookie: go on to sec_server_accept. -1 = drop. Else the length of an answer (cookie or refusal). */
int sec_server_filter(const sec_server *sv, const u8 *from, size_t from_len, u32 now_seconds, const u8 *pkt, int len, u8 *reply);

typedef struct sec_pending {
    u8 hello_id[8], cookie[SEC_COOKIE];
    u8 h[64], prk[64], key[32];
    u32 id;
    u8 work_bits;
    u8 reply[SEC_ACCEPT_SIZE];     /* sent again when the hello comes again */
} sec_pending;
typedef struct sec_joined { u8 key[SEC_KEY]; u8 password_ok, work_ok; } sec_joined;
int sec_server_refuse(const u8 *hello, int reason, u8 *reply);               /* a short no with a reason, for a hello that passed the filter. Returns its length */
int sec_server_accept(const sec_server *sv, sec_pending *p, const u8 *hello, int len, u32 id); /* fills p->reply. 0 ok, -1 drop */
int sec_server_finish(const sec_server *sv, sec_pending *p, const u8 *pkt, int len, sec_session *s, sec_joined *who); /* 0 ok, -1 drop and keep waiting */
static inline const u8 *sec_hello_id(const u8 *hello) { return hello + 7; }

/* --- client side --- */

typedef enum sec_step {
    SEC_NONE,                      /* packet ignored or nothing to do */
    SEC_HELLO,                     /* send sec_client_hello() now */
    SEC_WORK,                      /* solve c->work_bits over c->cookie, then sec_client_work() and send the hello */
    SEC_PASSWORD,                  /* make the key from c->pw_salt, then sec_client_password() and sec_client_finish() */
    SEC_FINISH,                    /* sec_client_finish() and send it until the first data packet arrives */
    SEC_FAILED,                    /* c->reason says why */
} sec_step;

typedef struct sec_client {
    const sec_identity *id;
    u8 state, reason, has_pin, has_cookie, cookies, do_work, has_work, work_bits, need_password, has_pw_key;
    u16 server_version;            /* after NET_VERSION */
    u8 hello_id[8], app_hash[SEC_APP_HASH], e_pk[32], e_sk[32], cookie[SEC_COOKIE], pinned[SEC_KEY];
    u64 work_nonce;
    u8 h[64], prk[64], key[32];
    u8 server_key[SEC_KEY], pw_salt[SEC_SALT], pw_key[32];
    u32 server_id;
} sec_client;
/* pinned: the server key remembered from the first contact, 0 if there was none. Afterwards c->server_key holds what to remember.
 * do_work: also pay a proof of work the server asks of keys it does not know. */
void sec_client_start(sec_client *c, const sec_identity *id, const u8 app_hash[SEC_APP_HASH], const u8 *pinned, int do_work);
int sec_client_hello(const sec_client *c, u8 out[SEC_HELLO_SIZE]);
sec_step sec_client_receive(sec_client *c, const u8 *pkt, int len);
void sec_client_work(sec_client *c, u64 nonce);
void sec_client_password(sec_client *c, const u8 key[32]);
int sec_client_finish(sec_client *c, u8 out[SEC_FINISH_SIZE], sec_session *s);
static inline u32 sec_client_id(const sec_client *c) { u32 v; memcpy(&v, c->hello_id, 4); return v; }  /* what the server puts in packets to us */
