/* make bench-net: what a full server costs. One process is the server (its simulation thread and its socket thread),
 * another one plays 128 clients over real UDP on this machine. Each client sends 30 small packets a second, the server
 * sends each of them 20 a second. Measured: CPU time of the server process per second of play, and bytes per packet. */
#include "net/host.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { CLIENTS = 128, UP = 30, DOWN = 20, UP_BYTES = 40, DOWN_BYTES = 400, WARM = 2, SECONDS = 10 };

static i64 clock_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (i64)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
static double cpu_s(void) {
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);            /* all threads of this process */
    return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6;
}
static void sleep_until(i64 when) { const i64 left = when - clock_us(); if (left > 0) usleep((useconds_t)left); }

static void clients(u16 port) {
    static host *h[CLIENTS];
    static host_conn conn[CLIENTS];
    static sec_identity id[CLIENTS];
    u8 payload[UP_BYTES] = { 0 }, app[SEC_APP_HASH] = "bench";
    char where[32];
    host_event e;
    snprintf(where, sizeof where, "127.0.0.1:%u", port);
    for (int i = 0; i < CLIENTS; i++) {
        host_config c;
        host_defaults(&c, 0);
        sec_identity_make(&id[i]);
        c.identity = &id[i];
        memcpy(c.app_hash, app, sizeof app);
        h[i] = host_create(&c);
        if (!h[i]) exit(2);
        conn[i] = host_connect(h[i], where, 0, 0, 0);
    }
    const i64 t0 = clock_us();
    for (i64 tick = 0;; tick++) {
        /* 1000 rounds a second; client i sends in the rounds that are its turn, 30 times a second */
        for (int i = 0; i < CLIENTS; i++) {
            host_update(h[i]);
            while (host_next(h[i], &e)) if (e.type == HOST_DISCONNECTED) conn[i] = host_connect(h[i], where, 0, 0, 0);
            if ((tick * UP + i * 7) % 1000 < UP && host_open(h[i], conn[i])) { host_send_unreliable(h[i], conn[i], payload, sizeof payload, 0); host_flush(h[i]); }
        }
        sleep_until(t0 + (tick + 1) * 1000);
    }
}

int main(int argc, char **argv) {
    int to_child[2];
    if (pipe(to_child)) return 1;
    const pid_t child = fork();
    if (child < 0) return 1;
    if (child == 0) {
        u16 port = 0;
        close(to_child[1]);
        if (read(to_child[0], &port, sizeof port) != sizeof port || !port || sec_init()) return 2;
        clients(port);
        return 0;
    }
    close(to_child[0]);
    sec_identity id;
    host_config c;
    host_event e;
    u8 payload[DOWN_BYTES] = { 0 };
    static host_conn conns[4096];
    if (sec_init()) return 1;
    sec_identity_make(&id);
    host_defaults(&c, 1);
    c.identity = &id; c.bind = "127.0.0.1"; c.name = "bench";
    c.stranger_rate = c.stranger_burst = 100000;       /* all 128 come from one address here */
    if (argc > 1) c.chan.ack_delay = atoll(argv[1]) * 1000;   /* bench_net 55: acknowledgements wait for the next state */
    memcpy(c.app_hash, "bench", 6);
    host *const h = host_create(&c);
    u16 port = h ? net_port(host_socket(h)) : 0;
    if (write(to_child[1], &port, sizeof port) != sizeof port || !h) { printf("bench_net: no sockets here, nothing measured\n"); kill(child, SIGTERM); return 0; }

    double cpu0 = 0;
    net_stats n0 = { 0 }, n1;
    u64 in = 0, delivered = 0, lost = 0, ticks = 0;
    i64 measure_from = 0;
    const i64 t0 = clock_us();
    for (i64 tick = 0;; tick++) {
        const i64 now = clock_us();
        host_update(h);
        while (host_next(h, &e)) {
            if (e.type == HOST_CONNECTED) conns[e.conn & 4095] = e.conn;
            if (e.type == HOST_DISCONNECTED) conns[e.conn & 4095] = 0;
            if (measure_from) { in += e.type == HOST_MESSAGE; delivered += e.type == HOST_DELIVERED; lost += e.type == HOST_LOST; }
        }
        if (!measure_from && host_count(h) == CLIENTS && now - t0 > WARM * 1000000) {
            measure_from = now; cpu0 = cpu_s();
            net_get_stats(host_socket(h), &n0);
        }
        if (!measure_from && now - t0 > 60000000) { printf("bench_net: only %d of %d clients joined in a minute\n", host_count(h), CLIENTS); break; }
        if (measure_from && now - measure_from >= SECONDS * 1000000ll) {
            const double cpu = cpu_s() - cpu0, span = (double)(now - measure_from) * 1e-6;
            host_stats st;
            float rtt = 0;
            int counted = 0;
            net_get_stats(host_socket(h), &n1);
            for (int i = 0; i < 4096; i++) if (conns[i] && !host_get_stats(h, conns[i], &st)) { rtt += st.chan.rtt_ms; counted++; }
            const double rx = (double)(n1.rx_packets - n0.rx_packets), tx = (double)(n1.tx_packets - n0.tx_packets);
            printf("bench_net: %d clients over real UDP on this machine, %.0f s; server ticks at 60 Hz\n", host_count(h), span);
            printf("bench_net: server process (simulation thread and socket thread): %.2f ms of CPU per second, %.2f us per packet\n", cpu / span * 1e3, cpu * 1e6 / (rx + tx));
            printf("bench_net: in %.1f packets/s per client (%.0f messages/s), out %.1f packets/s per client\n", rx / span / CLIENTS, (double)in / span / CLIENTS, tx / span / CLIENTS);
            printf("bench_net: in %.1f bytes per packet for %d of payload, out %.1f bytes per packet for %d of payload (UDP payload; IP and UDP add 28 or 48)\n",
                   (double)(n1.rx_bytes - n0.rx_bytes) / rx, UP_BYTES, (double)(n1.tx_bytes - n0.tx_bytes) / tx, DOWN_BYTES);
            printf("bench_net: %llu states confirmed, %llu given up as lost, mean round trip %.2f ms, ring full %llu times, %llu ticks\n",
                   (unsigned long long)delivered, (unsigned long long)lost, counted ? (double)(rtt / (float)counted) : 0, (unsigned long long)(n1.rx_full - n0.rx_full + n1.tx_full - n0.tx_full), (unsigned long long)ticks);
            break;
        }
        /* 60 ticks a second; every third one carries a state for everybody: 20 a second */
        if (tick % 3 == 0) {
            for (int i = 0; i < 4096; i++) if (conns[i]) host_send_unreliable(h, conns[i], payload, sizeof payload, 1 + (u32)tick);
            host_flush(h);
        }
        ticks += measure_from != 0;
        sleep_until(t0 + (tick + 1) * 1000000 / 60);
    }
    kill(child, SIGTERM);
    waitpid(child, 0, 0);
    host_destroy(h);
    return 0;
}
