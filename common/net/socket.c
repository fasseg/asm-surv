/* The socket's thread only moves packets between the kernel and two rings and runs the filter. It never allocates,
 * locks or logs. Everything that knows about connections stays on the thread that calls net_recv and net_send. */
#include "net/socket.h"
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { BATCH = 64, SIM_QUEUE = 4096, SIM_SOCKETS = 1024, SIM_TABLE = 4096 };

typedef struct slot { net_addr addr; i64 time; u32 len; u8 data[NET_MAX_PACKET]; } slot;
/* One writer, one reader. head belongs to the writer, tail to the reader. */
typedef struct ring { slot *slots; u32 mask; _Atomic u32 head, tail; } ring;

typedef struct sim_packet { i64 time; u64 order; net_addr from, to; int len; u8 *data; } sim_packet;

typedef struct counters { _Atomic u64 rx_packets, rx_bytes, tx_packets, tx_bytes, rx_full, rx_filtered, rx_oversize, tx_full, tx_failed, replies; } counters;

struct net_socket {
    int fd, wake, v4_only, threaded;
    u16 port;
    net_filter filter; void *filter_ctx;
    pthread_t thread;
    struct batch *work;            /* the thread's buffers */
    _Atomic int stop, dirty;
    ring rx, tx;
    counters n;
    /* simulated */
    net_sim *sim;
    net_addr addr;
    net_link link; int own_link;
    i64 line_free;                 /* when the line has sent everything queued so far */
    sim_packet *inbox; u32 in_head, in_tail;
};

struct net_sim {
    i64 now;
    rng r;
    u64 order;
    net_link link;
    sim_packet *heap; int count, cap;
    net_socket *sockets[SIM_SOCKETS]; int socket_count;
    net_socket *by_addr[SIM_TABLE];
    net_tap tap; void *tap_ctx;
    net_sim_stats n;
};

static i64 clock_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ll + t.tv_nsec / 1000;
}
#define COUNT_UP(field, by) atomic_fetch_add_explicit(&(field), (u64)(by), memory_order_relaxed)

/* --- addresses --- */

static const u8 v4_prefix[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };

int net_addr_is_v4(const net_addr *a) { return !memcmp(a->ip, v4_prefix, 12); }
int net_addr_same(const net_addr *a, const net_addr *b) { return !memcmp(a->ip, b->ip, 16) && a->port == b->port && a->scope == b->scope; }
int net_addr_host(const net_addr *a, u8 out[8]) {
    memset(out, 0, 8);
    if (net_addr_is_v4(a)) { memcpy(out, a->ip + 12, 4); return 4; }
    memcpy(out, a->ip, 8);
    return 8;
}

static int parse_port(const char *s, u16 *port) {
    if (!*s || strlen(s) > 5) return -1;
    u32 v = 0;
    for (; *s; s++) { if (*s < '0' || *s > '9') return -1; v = v * 10 + (u32)(*s - '0'); }
    if (v > 65535) return -1;
    *port = (u16)v;
    return 0;
}

int net_addr_parse(net_addr *a, const char *text, u16 default_port) {
    char host[128];
    const char *port = 0;
    *a = (net_addr){ .port = default_port };
    if (!text || strlen(text) >= sizeof host) return -1;
    if (text[0] == '[') {
        const char *const close = strchr(text, ']');
        if (!close || (close[1] && close[1] != ':')) return -1;
        snprintf(host, sizeof host, "%.*s", (int)(close - text - 1), text + 1);
        if (close[1]) port = close + 2;
    } else {
        snprintf(host, sizeof host, "%s", text);
        char *const colon = strchr(host, ':');
        if (colon && !strchr(colon + 1, ':')) { *colon = 0; port = text + (colon - host) + 1; }   /* one colon: a port. More: IPv6 */
    }
    if (port && parse_port(port, &a->port)) return -1;
    char *const zone = strchr(host, '%');
    if (zone) {
        *zone = 0;
        a->scope = if_nametoindex(zone + 1);
        u16 number = 0;
        if (!a->scope) { if (parse_port(zone + 1, &number)) return -1; a->scope = number; }
    }
    struct in_addr four;
    if (!zone && inet_pton(AF_INET, host, &four) == 1) { memcpy(a->ip, v4_prefix, 12); memcpy(a->ip + 12, &four, 4); return 0; }
    return inet_pton(AF_INET6, host, a->ip) == 1 ? 0 : -1;
}

const char *net_addr_text(const net_addr *a, char *buf, size_t size) {
    char ip[INET6_ADDRSTRLEN] = "?";
    if (net_addr_is_v4(a)) { inet_ntop(AF_INET, a->ip + 12, ip, sizeof ip); snprintf(buf, size, "%s:%u", ip, a->port); return buf; }
    inet_ntop(AF_INET6, a->ip, ip, sizeof ip);
    if (a->scope) snprintf(buf, size, "[%s%%%u]:%u", ip, a->scope, a->port); else snprintf(buf, size, "[%s]:%u", ip, a->port);
    return buf;
}

static socklen_t to_sockaddr(const net_socket *s, const net_addr *a, struct sockaddr_storage *out) {
    memset(out, 0, sizeof *out);
    if (s->v4_only) {
        struct sockaddr_in *const in = (struct sockaddr_in *)out;
        if (!net_addr_is_v4(a)) return 0;
        in->sin_family = AF_INET; in->sin_port = htons(a->port);
        memcpy(&in->sin_addr, a->ip + 12, 4);
        return sizeof *in;
    }
    struct sockaddr_in6 *const in = (struct sockaddr_in6 *)out;
    in->sin6_family = AF_INET6; in->sin6_port = htons(a->port); in->sin6_scope_id = a->scope;
    memcpy(&in->sin6_addr, a->ip, 16);
    return sizeof *in;
}

static int from_sockaddr(const struct sockaddr_storage *in, socklen_t len, net_addr *a) {
    *a = (net_addr){ 0 };
    if (in->ss_family == AF_INET && len >= sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *const four = (const struct sockaddr_in *)in;
        memcpy(a->ip, v4_prefix, 12); memcpy(a->ip + 12, &four->sin_addr, 4);
        a->port = ntohs(four->sin_port);
        return 0;
    }
    if (in->ss_family == AF_INET6 && len >= sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *const six = (const struct sockaddr_in6 *)in;
        memcpy(a->ip, &six->sin6_addr, 16);
        a->port = ntohs(six->sin6_port); a->scope = six->sin6_scope_id;
        return 0;
    }
    return -1;
}

/* --- names --- */

struct net_lookup {
    _Atomic int state, users;      /* state as net_lookup_poll returns it. Freed by whoever lets go last */
    char host[256], port[8];
    net_addr found[8];
};

static void lookup_release(net_lookup *l) { if (atomic_fetch_sub(&l->users, 1) == 1) free(l); }

static void *lookup_thread(void *arg) {
    net_lookup *const l = arg;
    const struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_ADDRCONFIG };
    struct addrinfo *list = 0;
    int count = 0;
    if (!getaddrinfo(l->host, l->port, &hints, &list)) {
        for (const struct addrinfo *i = list; i && count < (int)COUNT(l->found); i = i->ai_next) {
            struct sockaddr_storage ss = { 0 };
            if (i->ai_addrlen > sizeof ss) continue;
            memcpy(&ss, i->ai_addr, i->ai_addrlen);
            if (!from_sockaddr(&ss, i->ai_addrlen, &l->found[count])) count++;
        }
        freeaddrinfo(list);
    }
    atomic_store(&l->state, count ? count : -1);
    lookup_release(l);
    return 0;
}

net_lookup *net_lookup_start(const char *text, u16 default_port) {
    net_lookup *const l = calloc(1, sizeof *l);
    if (!l) return 0;
    atomic_store(&l->users, 1);
    atomic_store(&l->state, -1);
    if (!text || !*text || strlen(text) >= sizeof l->host) return l;
    if (!net_addr_parse(&l->found[0], text, default_port)) { atomic_store(&l->state, 1); return l; }
    u16 port = default_port;
    snprintf(l->host, sizeof l->host, "%s", text);
    char *const colon = strrchr(l->host, ':');
    if (colon) { *colon = 0; if (parse_port(colon + 1, &port) || strchr(l->host, ':')) return l; }
    for (const char *c = l->host; *c; c++) if ((u8)*c <= ' ' || *c == '/' || *c == '[' || *c == ']') return l;
    if (!l->host[0]) return l;
    snprintf(l->port, sizeof l->port, "%u", port);
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    atomic_store(&l->state, 0);
    atomic_store(&l->users, 2);
    if (pthread_create(&thread, &attr, lookup_thread, l)) { atomic_store(&l->users, 1); atomic_store(&l->state, -1); }
    pthread_attr_destroy(&attr);
    return l;
}

int net_lookup_poll(net_lookup *l, net_addr *out, int max) {
    const int state = l ? atomic_load(&l->state) : -1;
    if (state <= 0) return state;
    const int count = mini(state, max);
    memcpy(out, l->found, (size_t)count * sizeof *out);
    return count;
}

void net_lookup_free(net_lookup *l) { if (l) lookup_release(l); }

/* --- rings --- */

static int ring_make(ring *r, u32 want) {
    u32 size = 64;
    while (size < want && size < 1u << 16) size *= 2;
    r->slots = calloc(size, sizeof *r->slots);
    r->mask = size - 1;
    return r->slots ? 0 : -1;
}
static slot *ring_write(ring *r) {
    const u32 head = atomic_load_explicit(&r->head, memory_order_relaxed);
    return head - atomic_load_explicit(&r->tail, memory_order_acquire) > r->mask ? 0 : &r->slots[head & r->mask];
}
static void ring_written(ring *r) { atomic_store_explicit(&r->head, atomic_load_explicit(&r->head, memory_order_relaxed) + 1, memory_order_release); }
static u32 ring_waiting(ring *r) { return atomic_load_explicit(&r->head, memory_order_acquire) - atomic_load_explicit(&r->tail, memory_order_relaxed); }
static slot *ring_read(ring *r, u32 ahead) { return &r->slots[(atomic_load_explicit(&r->tail, memory_order_relaxed) + ahead) & r->mask]; }
static void ring_done(ring *r, u32 count) { atomic_store_explicit(&r->tail, atomic_load_explicit(&r->tail, memory_order_relaxed) + count, memory_order_release); }

/* --- real sockets --- */

/* The one place that decides what an arriving packet becomes. Returns the length to hand on, 0 if it ends here. */
static int filtered(net_socket *s, i64 now, const net_addr *from, const u8 *data, int len, u8 *reply, int *reply_len) {
    *reply_len = 0;
    if (!s->filter) return len;
    const int verdict = s->filter(s->filter_ctx, now, from, data, len, reply);
    if (verdict == NET_PASS) return len;
    COUNT_UP(s->n.rx_filtered, 1);
    if (verdict > 0 && verdict <= len) { *reply_len = verdict; COUNT_UP(s->n.replies, 1); }   /* never more than came in */
    return 0;
}

static void send_now(net_socket *s, const net_addr *to, const void *data, int len) {
    struct sockaddr_storage ss;
    const socklen_t n = to_sockaddr(s, to, &ss);
    if (n && sendto(s->fd, data, (size_t)len, MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&ss, n) == len) { COUNT_UP(s->n.tx_packets, 1); COUNT_UP(s->n.tx_bytes, len); }
    else COUNT_UP(s->n.tx_failed, 1);
}

typedef struct batch {
    struct mmsghdr msg[BATCH];
    struct iovec iov[BATCH];
    struct sockaddr_storage addr[BATCH];
    u8 data[BATCH][NET_MAX_PACKET + 1];   /* one more, to see that a packet was too long */
    u8 reply[NET_MAX_PACKET];
} batch;

static void thread_receive(net_socket *s, batch *b) {
    for (int round = 0; round < 8; round++) {
        for (int i = 0; i < BATCH; i++) {
            b->iov[i] = (struct iovec){ b->data[i], sizeof b->data[i] };
            b->msg[i].msg_hdr = (struct msghdr){ .msg_name = &b->addr[i], .msg_namelen = sizeof b->addr[i], .msg_iov = &b->iov[i], .msg_iovlen = 1 };
        }
        const int got = recvmmsg(s->fd, b->msg, BATCH, MSG_DONTWAIT, 0);
        if (got <= 0) return;
        const i64 now = clock_us();
        for (int i = 0; i < got; i++) {
            const int len = (int)b->msg[i].msg_len;
            net_addr from;
            if (len < 1 || len > NET_MAX_PACKET) { COUNT_UP(s->n.rx_oversize, 1); continue; }
            if (from_sockaddr(&b->addr[i], b->msg[i].msg_hdr.msg_namelen, &from)) continue;
            COUNT_UP(s->n.rx_packets, 1); COUNT_UP(s->n.rx_bytes, len);
            int reply_len;
            if (!filtered(s, now, &from, b->data[i], len, b->reply, &reply_len)) { if (reply_len) send_now(s, &from, b->reply, reply_len); continue; }
            slot *const to = ring_write(&s->rx);
            if (!to) { COUNT_UP(s->n.rx_full, 1); continue; }
            to->addr = from; to->time = now; to->len = (u32)len;
            memcpy(to->data, b->data[i], (size_t)len);
            ring_written(&s->rx);
        }
        if (got < BATCH) return;
    }
}

/* Returns 1 when the kernel wants us to wait before sending more */
static int thread_send(net_socket *s, batch *b) {
    for (;;) {
        const u32 waiting = ring_waiting(&s->tx);
        int count = 0;
        if (!waiting) return 0;
        for (; (u32)count < waiting && count < BATCH; count++) {
            slot *const from = ring_read(&s->tx, (u32)count);
            const socklen_t n = to_sockaddr(s, &from->addr, &b->addr[count]);
            if (!n) break;
            b->iov[count] = (struct iovec){ from->data, from->len };
            b->msg[count].msg_hdr = (struct msghdr){ .msg_name = &b->addr[count], .msg_namelen = n, .msg_iov = &b->iov[count], .msg_iovlen = 1 };
        }
        const int sent = count ? sendmmsg(s->fd, b->msg, (unsigned)count, MSG_DONTWAIT | MSG_NOSIGNAL) : -1;
        if (sent < 0) {
            if (count && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS)) return 1;
            if (count && errno == EINTR) continue;
            ring_done(&s->tx, 1);            /* the first in line can't be sent at all */
            COUNT_UP(s->n.tx_failed, 1);
            continue;
        }
        for (int i = 0; i < sent; i++) COUNT_UP(s->n.tx_bytes, b->iov[i].iov_len);
        COUNT_UP(s->n.tx_packets, sent);
        ring_done(&s->tx, (u32)sent);
    }
}

static void *socket_thread(void *arg) {
    net_socket *const s = arg;
    int blocked = 0;
    while (!atomic_load_explicit(&s->stop, memory_order_acquire)) {
        struct pollfd fds[2] = { { s->fd, (short)(POLLIN | (blocked ? POLLOUT : 0)), 0 }, { s->wake, POLLIN, 0 } };
        if (poll(fds, 2, 100) < 0 && errno != EINTR) break;
        if (fds[1].revents & POLLIN) { u64 count; if (read(s->wake, &count, sizeof count) < 0) { /* nothing to drain */ } }
        blocked = thread_send(s, s->work);
        thread_receive(s, s->work);
    }
    return 0;
}

static int open_fd(const net_config *c, int *v4_only, u16 *port) {
    net_addr at = { .port = c->port };
    const int any = !c->bind || !*c->bind;
    if (!any && net_addr_parse(&at, c->bind, c->port)) { log_msg("net: can't listen on '%s': not an address", c->bind); return -1; }
    at.port = c->port;
    for (int four = 0; four < 2; four++) {
        if (four && !any && !net_addr_is_v4(&at)) break;
        const int fd = socket(four ? AF_INET : AF_INET6, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
        if (fd < 0) continue;
        const int off = 0, on = 1, big = 4 << 20;
        net_socket probe = { .v4_only = four };
        struct sockaddr_storage ss;
        if (!four && setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off)) { close(fd); continue; }
        if (c->broadcast) setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
        if (c->threaded) { setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big); setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big); }
        socklen_t n = to_sockaddr(&probe, &at, &ss);
        if (any && four) { memset(&ss, 0, sizeof ss); ((struct sockaddr_in *)&ss)->sin_family = AF_INET; ((struct sockaddr_in *)&ss)->sin_port = htons(c->port); n = sizeof(struct sockaddr_in); }
        if (!n || bind(fd, (struct sockaddr *)&ss, n)) { close(fd); continue; }
        n = sizeof ss;
        net_addr bound = { 0 };
        if (getsockname(fd, (struct sockaddr *)&ss, &n) || from_sockaddr(&ss, n, &bound)) { close(fd); continue; }
        *v4_only = four;
        *port = bound.port;
        return fd;
    }
    return -1;
}

net_socket *net_open(const net_config *c) {
    net_socket *const s = calloc(1, sizeof *s);
    if (!s) return 0;
    s->wake = -1;
    s->filter = c->filter; s->filter_ctx = c->filter_ctx;
    s->fd = open_fd(c, &s->v4_only, &s->port);
    if (s->fd < 0) { free(s); return 0; }
    if (!c->threaded) return s;
    s->wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    s->work = calloc(1, sizeof *s->work);
    if (s->wake < 0 || !s->work || ring_make(&s->rx, c->queue ? c->queue : 4096) || ring_make(&s->tx, c->queue ? c->queue : 4096) || pthread_create(&s->thread, 0, socket_thread, s)) {
        log_msg("net: can't start the socket thread");
        if (s->wake >= 0) close(s->wake);
        close(s->fd);
        free(s->rx.slots); free(s->tx.slots); free(s->work); free(s);
        return 0;
    }
    s->threaded = 1;
    return s;
}

static void sim_forget(net_socket *s);

void net_close(net_socket *s) {
    if (!s) return;
    if (s->sim) { sim_forget(s); free(s->inbox); free(s); return; }
    if (s->threaded) {
        const u64 one = 1;
        net_flush(s);
        for (int i = 0; i < 50 && ring_waiting(&s->tx); i++) usleep(1000);   /* let the goodbyes leave */
        atomic_store_explicit(&s->stop, 1, memory_order_release);
        if (write(s->wake, &one, sizeof one) < 0) { /* the thread also wakes by itself */ }
        pthread_join(s->thread, 0);
        close(s->wake);
    }
    close(s->fd);
    free(s->rx.slots); free(s->tx.slots); free(s->work);
    free(s);
}

static int sim_recv(net_socket *s, net_addr *from, u8 *buf, int cap, i64 *when);
static int sim_send(net_sim *w, net_socket *s, const net_addr *from, const net_addr *to, const void *data, int len);

int net_recv(net_socket *s, net_addr *from, u8 *buf, int cap, i64 *when) {
    if (s->sim) return sim_recv(s, from, buf, cap, when);
    if (s->threaded) {
        while (ring_waiting(&s->rx)) {
            const slot *const in = ring_read(&s->rx, 0);
            const int len = (int)in->len;
            if (len <= cap) { memcpy(buf, in->data, (size_t)len); *from = in->addr; if (when) *when = in->time; }
            ring_done(&s->rx, 1);
            if (len <= cap) return len;
        }
        return 0;
    }
    for (int tries = 0; tries < 64; tries++) {
        u8 data[NET_MAX_PACKET + 1], reply[NET_MAX_PACKET];
        struct sockaddr_storage ss;
        socklen_t n = sizeof ss;
        const ssize_t got = recvfrom(s->fd, data, sizeof data, MSG_DONTWAIT, (struct sockaddr *)&ss, &n);
        if (got < 0) { if (errno == EINTR) continue; return 0; }
        if (got < 1 || got > NET_MAX_PACKET || got > cap) { COUNT_UP(s->n.rx_oversize, 1); continue; }
        if (from_sockaddr(&ss, n, from)) continue;
        COUNT_UP(s->n.rx_packets, 1); COUNT_UP(s->n.rx_bytes, got);
        const i64 now = clock_us();
        int reply_len;
        if (!filtered(s, now, from, data, (int)got, reply, &reply_len)) { if (reply_len) send_now(s, from, reply, reply_len); continue; }
        memcpy(buf, data, (size_t)got);
        if (when) *when = now;
        return (int)got;
    }
    return 0;
}

int net_send(net_socket *s, const net_addr *to, const void *data, int len) {
    if (len < 1 || len > NET_MAX_PACKET) return -1;
    if (s->sim) return sim_send(s->sim, s, &s->addr, to, data, len);
    if (!s->threaded) { send_now(s, to, data, len); return 0; }
    slot *const out = ring_write(&s->tx);
    if (!out) { COUNT_UP(s->n.tx_full, 1); return -1; }
    out->addr = *to; out->len = (u32)len;
    memcpy(out->data, data, (size_t)len);
    ring_written(&s->tx);
    atomic_store_explicit(&s->dirty, 1, memory_order_relaxed);
    return 0;
}

void net_flush(net_socket *s) {
    const u64 one = 1;
    if (s->sim || !s->threaded || !atomic_exchange_explicit(&s->dirty, 0, memory_order_relaxed)) return;
    if (write(s->wake, &one, sizeof one) < 0) { /* full means it is already awake */ }
}

i64 net_now(const net_socket *s) { return s->sim ? net_sim_now(s->sim) : clock_us(); }
u16 net_port(const net_socket *s) { return s->sim ? s->addr.port : s->port; }
int net_simulated(const net_socket *s) { return s->sim != 0; }

void net_get_stats(const net_socket *s, net_stats *out) {
    const counters *const n = &s->n;
    *out = (net_stats){ atomic_load(&n->rx_packets), atomic_load(&n->rx_bytes), atomic_load(&n->tx_packets), atomic_load(&n->tx_bytes), atomic_load(&n->rx_full),
                        atomic_load(&n->rx_filtered), atomic_load(&n->rx_oversize), atomic_load(&n->tx_full), atomic_load(&n->tx_failed), atomic_load(&n->replies) };
}

int net_lan_targets(const net_socket *s, net_addr *out, int max, u16 port) {
    int count = 0;
    if (max < 1) return 0;
    if (s->sim) { net_addr_parse(&out[0], "255.255.255.255", port); return 1; }
    net_addr_parse(&out[count++], "127.0.0.1", port);        /* a server on this machine */
    struct ifaddrs *list = 0;
    if (getifaddrs(&list)) return count;
    for (const struct ifaddrs *i = list; i && count < max; i = i->ifa_next) {
        if (!i->ifa_addr || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        net_addr a = { 0 };
        if (i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) && i->ifa_broadaddr) {
            struct sockaddr_storage ss = { 0 };
            memcpy(&ss, i->ifa_broadaddr, sizeof(struct sockaddr_in));
            if (from_sockaddr(&ss, sizeof(struct sockaddr_in), &a)) continue;
        } else if (i->ifa_addr->sa_family == AF_INET6 && (i->ifa_flags & IFF_MULTICAST) && !s->v4_only) {
            net_addr_parse(&a, "ff02::1", port);              /* all nodes on that link */
            a.scope = if_nametoindex(i->ifa_name);
            if (!a.scope) continue;
        } else continue;
        a.port = port;
        int known = 0;
        for (int k = 0; k < count; k++) known |= net_addr_same(&out[k], &a);
        if (!known) out[count++] = a;
    }
    freeifaddrs(list);
    return count;
}

/* --- simulated network --- */

net_sim *net_sim_create(u64 seed) {
    net_sim *const w = calloc(1, sizeof *w);
    if (!w) die("net: out of memory");
    w->r = rng_seed(seed);
    w->now = 1000000;              /* not zero, so that "never" and "at the start" differ */
    return w;
}

void net_sim_destroy(net_sim *w) {
    if (!w) return;
    for (int i = 0; i < w->count; i++) free(w->heap[i].data);
    free(w->heap);
    free(w);
}

i64 net_sim_now(const net_sim *w) { return w->now; }
void net_sim_link(net_sim *w, const net_link *l) { w->link = *l; }
void net_sim_link_of(net_socket *s, const net_link *l) { s->own_link = l != 0; if (l) s->link = *l; }
void net_sim_tap(net_sim *w, net_tap tap, void *ctx) { w->tap = tap; w->tap_ctx = ctx; }
void net_sim_get_stats(const net_sim *w, net_sim_stats *out) { *out = w->n; }

static u32 sim_bucket(const net_addr *a) { return (u32)hash_bytes(a->ip, 16, a->port) & (SIM_TABLE - 1); }
static void sim_index(net_sim *w) {
    memset(w->by_addr, 0, sizeof w->by_addr);
    for (int i = 0; i < w->socket_count; i++) {
        u32 at = sim_bucket(&w->sockets[i]->addr);
        while (w->by_addr[at]) at = (at + 1) & (SIM_TABLE - 1);
        w->by_addr[at] = w->sockets[i];
    }
}
static net_socket *sim_find(net_sim *w, const net_addr *a) {
    for (u32 at = sim_bucket(a); w->by_addr[at]; at = (at + 1) & (SIM_TABLE - 1)) if (net_addr_same(&w->by_addr[at]->addr, a)) return w->by_addr[at];
    return 0;
}

net_socket *net_sim_open(net_sim *w, const char *addr, net_filter filter, void *filter_ctx) {
    net_socket *const s = calloc(1, sizeof *s);
    if (!s || w->socket_count >= SIM_SOCKETS || net_addr_parse(&s->addr, addr, 0)) die("net: can't open simulated socket %s", addr);
    s->inbox = calloc(SIM_QUEUE, sizeof *s->inbox);
    if (!s->inbox) die("net: out of memory");
    s->sim = w; s->fd = s->wake = -1;
    s->filter = filter; s->filter_ctx = filter_ctx;
    w->sockets[w->socket_count++] = s;
    sim_index(w);
    return s;
}

void net_sim_move(net_socket *s, const char *addr) {
    if (!s->sim || net_addr_parse(&s->addr, addr, 0)) die("net: can't move simulated socket to %s", addr);
    sim_index(s->sim);
}

static void sim_forget(net_socket *s) {
    net_sim *const w = s->sim;
    for (; s->in_tail != s->in_head; s->in_tail++) free(s->inbox[s->in_tail % SIM_QUEUE].data);
    for (int i = 0; i < w->socket_count; i++) if (w->sockets[i] == s) { w->sockets[i] = w->sockets[--w->socket_count]; break; }
    sim_index(w);
}

static int sooner(const sim_packet *a, const sim_packet *b) { return a->time != b->time ? a->time < b->time : a->order < b->order; }

static void heap_push(net_sim *w, sim_packet p) {
    if (w->count == w->cap) {
        w->cap = w->cap ? w->cap * 2 : 1024;
        w->heap = realloc(w->heap, (size_t)w->cap * sizeof *w->heap);
        if (!w->heap) die("net: out of memory");
    }
    int i = w->count++;
    for (; i && sooner(&p, &w->heap[(i - 1) / 2]); i = (i - 1) / 2) w->heap[i] = w->heap[(i - 1) / 2];
    w->heap[i] = p;
}

static sim_packet heap_pop(net_sim *w) {
    const sim_packet top = w->heap[0], last = w->heap[--w->count];
    int i = 0;
    for (;;) {
        int child = 2 * i + 1;
        if (child >= w->count) break;
        if (child + 1 < w->count && sooner(&w->heap[child + 1], &w->heap[child])) child++;
        if (!sooner(&w->heap[child], &last)) break;
        w->heap[i] = w->heap[child];
        i = child;
    }
    if (w->count) w->heap[i] = last;
    return top;
}

static void sim_schedule(net_sim *w, const net_link *l, i64 leave, const net_addr *from, const net_addr *to, const u8 *data, int len) {
    sim_packet p = { .order = w->order++, .from = *from, .to = *to, .len = len };
    p.time = leave + (i64)((l->delay_ms + l->jitter_ms * rng_f(&w->r)) * 1000);
    if (l->reorder > 0 && rng_f(&w->r) < l->reorder) { p.time += (i64)(l->reorder_ms * 1000); w->n.reordered++; }
    p.data = malloc((size_t)len);
    if (!p.data) die("net: out of memory");
    memcpy(p.data, data, (size_t)len);
    heap_push(w, p);
}

static int sim_send(net_sim *w, net_socket *s, const net_addr *from, const net_addr *to, const void *data, int len) {
    u8 copy[NET_MAX_PACKET];
    const net_link *const l = s && s->own_link ? &s->link : &w->link;
    if (len < 1 || len > NET_MAX_PACKET) return -1;
    memcpy(copy, data, (size_t)len);
    if (s) { COUNT_UP(s->n.tx_packets, 1); COUNT_UP(s->n.tx_bytes, len); }
    w->n.sent++; w->n.bytes += (u64)len;
    if (w->tap && (!w->tap(w->tap_ctx, from, to, copy, &len) || len < 1 || len > NET_MAX_PACKET)) return 0;
    if (l->loss > 0 && rng_f(&w->r) < l->loss) { w->n.lost++; return 0; }
    i64 leave = w->now;
    if (l->bandwidth > 0 && s) {
        const i64 start = s->line_free > w->now ? s->line_free : w->now;
        if (start - w->now > (i64)((l->queue_ms > 0 ? l->queue_ms : 200) * 1000)) { w->n.queue_drops++; return 0; }
        leave = s->line_free = start + (i64)((double)len * 1e6 / (double)l->bandwidth);
    }
    sim_schedule(w, l, leave, from, to, copy, len);
    if (l->duplicate > 0 && rng_f(&w->r) < l->duplicate) { w->n.duplicated++; sim_schedule(w, l, leave, from, to, copy, len); }
    return 0;
}

void net_sim_inject(net_sim *w, const net_addr *from, const net_addr *to, const void *data, int len) { sim_send(w, 0, from, to, data, len); }

static void sim_deliver(net_sim *w, net_socket *s, sim_packet *p) {
    u8 reply[NET_MAX_PACKET];
    int reply_len;
    COUNT_UP(s->n.rx_packets, 1); COUNT_UP(s->n.rx_bytes, p->len);
    if (!filtered(s, w->now, &p->from, p->data, p->len, reply, &reply_len)) {
        if (reply_len) sim_send(w, s, &s->addr, &p->from, reply, reply_len);
        free(p->data);
        return;
    }
    if (s->in_head - s->in_tail >= SIM_QUEUE) { COUNT_UP(s->n.rx_full, 1); free(p->data); return; }
    s->inbox[s->in_head++ % SIM_QUEUE] = *p;
    w->n.delivered++;
}

void net_sim_advance(net_sim *w, i64 microseconds) {
    static const u8 everyone[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 255, 255, 255, 255 };
    const i64 until = w->now + microseconds;
    while (w->count && w->heap[0].time <= until) {
        sim_packet p = heap_pop(w);
        if (p.time > w->now) w->now = p.time;
        if (!memcmp(p.to.ip, everyone, 16)) {
            /* A broadcast reaches every socket on that port but the sender's */
            for (int i = 0; i < w->socket_count; i++) {
                net_socket *const s = w->sockets[i];
                if (s->addr.port != p.to.port || net_addr_same(&s->addr, &p.from)) continue;
                sim_packet copy = p;
                copy.data = malloc((size_t)p.len);
                if (!copy.data) die("net: out of memory");
                memcpy(copy.data, p.data, (size_t)p.len);
                sim_deliver(w, s, &copy);
            }
            free(p.data);
            continue;
        }
        net_socket *const to = sim_find(w, &p.to);
        if (!to) { w->n.no_route++; free(p.data); continue; }
        sim_deliver(w, to, &p);
    }
    w->now = until;
}

static int sim_recv(net_socket *s, net_addr *from, u8 *buf, int cap, i64 *when) {
    while (s->in_tail != s->in_head) {
        sim_packet *const p = &s->inbox[s->in_tail++ % SIM_QUEUE];
        const int len = p->len;
        if (len <= cap) { memcpy(buf, p->data, (size_t)len); *from = p->from; if (when) *when = p->time; }
        free(p->data);
        if (len <= cap) return len;
    }
    return 0;
}
