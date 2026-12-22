/* UDP over IPv4 and IPv6 from one socket, never blocking the caller. A server socket gets its own thread, which talks to the
 * simulation thread through two rings, like the audio thread. The same calls also drive a simulated network for tests:
 * delay, jitter, loss, duplicates, reordering and bandwidth, from a seed and in virtual time. */
#pragma once
#include "core/base.h"

enum { NET_MAX_PACKET = 1200 };   /* UDP payload. Fits every IPv6 path (1280) without fragments */

/* IPv4 is kept as ::ffff:a.b.c.d. Port in host order. */
typedef struct net_addr { u8 ip[16]; u16 port, pad; u32 scope; } net_addr;

int net_addr_parse(net_addr *a, const char *text, u16 default_port);       /* numbers only: 1.2.3.4:5, [::1]:5, fe80::1%eth0. 0 ok */
const char *net_addr_text(const net_addr *a, char *buf, size_t size);      /* returns buf */
int net_addr_same(const net_addr *a, const net_addr *b);
int net_addr_is_v4(const net_addr *a);
int net_addr_host(const net_addr *a, u8 out[8]);                           /* what one customer owns: the IPv4 address or the IPv6 /64. Returns its length */

/* Names are looked up on a thread of their own, the game keeps running. Numbers are done at once. */
typedef struct net_lookup net_lookup;
net_lookup *net_lookup_start(const char *text, u16 default_port);          /* "host", "host:port" or anything net_addr_parse takes */
int net_lookup_poll(net_lookup *l, net_addr *out, int max);                /* 0 still asking, -1 failed, else how many addresses */
void net_lookup_free(net_lookup *l);                                       /* at any time */

/* Looks at every arriving packet before it is queued; on a threaded socket that happens on the socket's thread.
 * Returns NET_PASS, NET_DROP, or the length of an answer written to `reply`. An answer longer than the packet that
 * asked for it is never sent: nobody can use the server to make traffic bigger. */
enum { NET_PASS = 0, NET_DROP = -1 };
typedef int (*net_filter)(void *ctx, i64 now, const net_addr *from, const u8 *data, int len, u8 *reply);

typedef struct net_config {
    const char *bind;              /* number to listen on, 0 = all */
    u16 port;                      /* 0 = any free one */
    u8 threaded, broadcast;
    net_filter filter; void *filter_ctx;
    u32 queue;                     /* packets per ring, threaded only. 0 = 4096 */
} net_config;
typedef struct net_stats { u64 rx_packets, rx_bytes, tx_packets, tx_bytes, rx_full, rx_filtered, rx_oversize, tx_full, tx_failed, replies; } net_stats;

typedef struct net_socket net_socket;
net_socket *net_open(const net_config *c);                                 /* 0 when there is no network to open */
void net_close(net_socket *s);
int net_recv(net_socket *s, net_addr *from, u8 *buf, int cap, i64 *when);  /* length, 0 when nothing waits. when: arrival, may be 0 */
int net_send(net_socket *s, const net_addr *to, const void *data, int len);/* 0 taken, -1 dropped */
void net_flush(net_socket *s);                                             /* after a round of net_send */
i64 net_now(const net_socket *s);                                          /* microseconds, real or simulated */
u16 net_port(const net_socket *s);
int net_simulated(const net_socket *s);
void net_get_stats(const net_socket *s, net_stats *out);
int net_lan_targets(const net_socket *s, net_addr *out, int max, u16 port);/* where to shout so that the whole local network hears it */

/* --- simulated network --- */

typedef struct net_link {
    float delay_ms, jitter_ms;     /* every packet takes delay + 0..jitter */
    float loss, duplicate;         /* chance per packet */
    float reorder, reorder_ms;     /* chance to be held back by reorder_ms */
    float bandwidth;               /* bytes per second, 0 = endless */
    float queue_ms;                /* packets that would wait longer for the line are dropped. 0 = 200 */
} net_link;
/* Sees each packet as it is sent and may change it. Return 0 to drop it. */
typedef int (*net_tap)(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len);
typedef struct net_sim_stats { u64 sent, delivered, lost, duplicated, reordered, queue_drops, no_route, bytes; } net_sim_stats;

typedef struct net_sim net_sim;
net_sim *net_sim_create(u64 seed);
void net_sim_destroy(net_sim *w);                                          /* after its sockets are closed */
net_socket *net_sim_open(net_sim *w, const char *addr, net_filter filter, void *filter_ctx);
void net_sim_move(net_socket *s, const char *addr);                            /* a new address, as when a home router forgets its mapping */
void net_sim_link(net_sim *w, const net_link *l);                          /* for everybody */
void net_sim_link_of(net_socket *s, const net_link *l);                    /* for what this socket sends. 0 = back to the common one */
void net_sim_tap(net_sim *w, net_tap tap, void *ctx);
void net_sim_inject(net_sim *w, const net_addr *from, const net_addr *to, const void *data, int len); /* a packet with any sender, past tap and link */
void net_sim_advance(net_sim *w, i64 microseconds);
i64 net_sim_now(const net_sim *w);
void net_sim_get_stats(const net_sim *w, net_sim_stats *out);
