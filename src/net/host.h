/* Connections for a game: a server that many clients join, or a client that joins one. Owns the socket, runs the
 * handshake and one channel per connection, and hands out events. One thread calls it; a server's socket has its own.
 * It measures and counts, it never judges: what the numbers mean is for the caller to decide. */
#pragma once
#include "net/channel.h"
#include "net/socket.h"

enum { HOST_NAME = 48, HOST_OUT = 8, HOST_QUERY_SIZE = 256, HOST_INFO_SIZE = 193 };

typedef u32 host_conn;             /* 0 = none. A number is not used again for a long time */

typedef enum host_event_type {
    HOST_NONE,
    HOST_CONNECTED,                /* both sides have proved who they are; host_key() says who */
    HOST_MESSAGE,
    HOST_DISCONNECTED,             /* also the end of a host_connect that never got through. The last event of that connection */
    HOST_DELIVERED, HOST_LOST,     /* fate of an unreliable message sent with a tag */
    HOST_PROGRESS,                 /* of a large message on its way in */
    HOST_FOUND,                    /* a server answered host_discover or host_query */
} host_event_type;

typedef struct host_info {
    net_addr addr;
    char name[HOST_NAME];
    u8 key[SEC_KEY];               /* the answer is signed with it: compare with the key remembered for a favourite */
    u16 version, players, slots;
    u8 password, same_content;     /* same_content: its application hash is ours */
    float ping_ms;
} host_info;

typedef struct host_event {
    host_event_type type;
    host_conn conn;
    int stream;                    /* message, progress. CHAN_UNRELIABLE for unreliable ones */
    const u8 *data; u32 len;       /* message. Valid until the host_update after all events were read */
    u32 tag;                       /* delivered, lost */
    u32 have, total;               /* progress */
    int reason, by_peer;           /* disconnected: a net_reason, and whether the other side said so */
    const char *text;
    const host_info *info;         /* found */
} host_event;

typedef struct host_config {
    const sec_identity *identity;
    u8 app_hash[SEC_APP_HASH];     /* both sides must have the same: build and content */
    const char *bind; u16 port;    /* port 0 = any, for clients */
    net_sim *sim; const char *sim_addr;   /* tests: live in a simulated network instead */
    /* --- server --- */
    u8 listen;
    u16 max_conns, reserved;       /* reserved: further places only for connections whose role is not 0 */
    const char *password, *name;
    u8 work_bits;                  /* proof of work asked of keys `admit` does not call known. 0 = none */
    /* Called when a client has proved its key. Return NET_OK or the reason to refuse (NET_BANNED ...).
     * *known = 1 spares the key the proof of work; *role is kept with the connection. */
    int (*admit)(void *ctx, const u8 key[SEC_KEY], const net_addr *from, int *known, u8 *role);
    void *admit_ctx;
    /* --- limits --- */
    float stranger_rate, stranger_burst;   /* handshake and query packets per second taken from one address (IPv4 address or IPv6 /64) */
    float accept_rate;                     /* handshakes started per second, all addresses together */
    float conn_rate, conn_burst;           /* packets per second taken from one connection; more are dropped and counted. 0 = no limit (clients) */
    chan_config chan;
} host_config;
void host_defaults(host_config *c, int server);

/* Plain numbers about one connection, for whoever watches over fair play */
typedef struct host_stats {
    chan_stats chan;               /* round trip, loss, malformed, silence and burst ... */
    float rx_packets_s, rx_bytes_s, tx_packets_s, tx_bytes_s;   /* over the last full second */
    u64 refused;                   /* packets dropped by conn_rate */
    u64 moved;                     /* times the connection changed its address */
    i64 age;                       /* microseconds since it was made */
} host_stats;
typedef struct host_totals { u64 accepted, joined, refused, busy, bad_finish, stranger_limited, unknown_id, queries; } host_totals;

typedef struct host host;
host *host_create(const host_config *c);                                   /* 0: no socket, or the password could not be set up */
void host_destroy(host *h);                                                /* says goodbye to everybody */
void host_update(host *h);                                                 /* take in what arrived, run the clocks, send what is due */
void host_flush(host *h);                                                  /* send what was queued since, without waiting for the next update */
int host_next(host *h, host_event *e);                                     /* 1 = an event was written */
u8 *host_take(host *h, const host_event *e);                               /* a large message becomes the caller's to free(). 0 if it was a small one */

/* password and pinned may be 0. pinned: the key this server showed last time; NET_KEY_CHANGED if it shows another */
host_conn host_connect(host *h, const char *address, u16 default_port, const char *password, const u8 *pinned);
int host_send(host *h, host_conn c, int stream, const void *data, u32 len);            /* reliable, ordered per stream. 0 taken */
int host_send_owned(host *h, host_conn c, int stream, u8 *data, u32 len);              /* takes a malloc'ed block, also when it refuses */
int host_send_unreliable(host *h, host_conn c, const void *data, u32 len, u32 tag);    /* tag != 0: a delivered or lost event follows */
void host_kick(host *h, host_conn c, int reason, const char *text);                    /* also how a client leaves */
int host_budget(const host *h, host_conn c);                                           /* bytes the path takes right now */

int host_open(const host *h, host_conn c);                                 /* 1 while messages can be sent */
const u8 *host_key(const host *h, host_conn c);                            /* the other side's identity. 0 before it is known */
int host_role(const host *h, host_conn c);                                 /* -1: no such connection */
void host_set_role(host *h, host_conn c, u8 role);
const net_addr *host_addr(const host *h, host_conn c);
int host_get_stats(const host *h, host_conn c, host_stats *out);           /* 0 ok. Also works while the disconnected event is being handled */
void host_gap_reset(host *h, host_conn c);
void host_malformed(host *h, host_conn c);                                 /* the game could not decode a message from it */
int host_sending(const host *h, host_conn c, int stream, u32 *done, u32 *total);
void host_set_work(host *h, int bits);
void host_get_totals(const host *h, host_totals *out);
int host_count(const host *h);                                             /* connections that came in and are up */
net_socket *host_socket(host *h);

void host_discover(host *h, u16 port);                                     /* ask the local network; answers come as HOST_FOUND */
void host_query(host *h, const net_addr *to);                              /* ask one server, e.g. a favourite */
