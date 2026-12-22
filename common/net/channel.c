/* A packet's protected part is: a header with our acknowledgement, then frames until the end.
 * Acknowledgements name packets, not messages. For every packet that matters we remember which fragments and which
 * tagged messages it carried, and when the other side confirms it or it is given up, they are told. */
#include "net/channel.h"
#include "net/bits.h"
#include <stdio.h>
#include <stdlib.h>

enum { F_PING = 1, F_CLOSE, F_CHALLENGE, F_RESPONSE, F_UNRELIABLE, F_ACK, F_STREAM = 0x10, F_LAST = 4, F_MANY = 8 };
enum { FRAG_FREE, FRAG_WAIT, FRAG_AGAIN, FRAG_FLIGHT, FRAG_ACKED };   /* WAIT: never sent. AGAIN: its packet was lost */
enum {
    MSS = 1200, MIN_CWND = 4 * MSS, START_CWND = 12 * MSS, QUEUE_TARGET = 4 * MSS,
    ACK_EVERY = 4,                 /* packets that may wait for an answer; with 32 bits of history every packet is named eight times */
    ACK_SHIFT = 9, ACK_TRUST = 127 << ACK_SHIFT,   /* the answering delay is told in steps of 512 us and believed up to 65 ms */
    MAX_REFS = 12, UQ_BYTES = 16384, UQ_HEAD = 6,
    CLOSE_SENDS = 3, BURST_WINDOW = 100000, FIRST_PTO = 300000, SLACK = 20000, BASE_FLOOR = 10000,
};

typedef struct tx_msg { struct tx_msg *next; u8 *data; u32 len, cut, acked; u64 end; u8 owned; } tx_msg;
typedef struct tx_frag { tx_msg *msg; u64 pn; u32 off; u16 len; u8 state, flags; } tx_frag;
typedef struct tx_stream {
    tx_msg *head, *tail, *cutting;  /* oldest unconfirmed message; newest; the one fragments are being cut from */
    tx_frag *ring;
    u64 base, next, resend;         /* fragments base..next exist; none below resend waits to be sent */
    u32 mask, bytes;
} tx_stream;

typedef struct rx_frag { u8 *data; u32 total; u16 len; u8 flags, used; } rx_frag;
typedef struct rx_stream {
    rx_frag *ring;                  /* fragments that came before their turn. Made when first needed */
    u64 next;
    u8 *msg; u32 msg_len, msg_cap, msg_total;
    u8 assembling;
} rx_stream;

typedef struct sent {
    u64 pn, seq[MAX_REFS];
    i64 time;
    u32 tag[CHAN_TAGS];
    u16 bytes;
    u8 used, refs, tags, stream[MAX_REFS];
} sent;

typedef struct head { u32 has_ack, delay, token, ack, ack_token, bits; } head;
typedef struct frag_head { u32 type; u64 seq, total, len; } frag_head;

struct chan {
    chan_config cfg;
    sec_session s;
    u8 token_key[16];
    i64 now, arrival, last_rx, last_eliciting, last_ping;
    int state, reason, by_peer, close_sends;
    i64 close_next;
    char text[CHAN_TEXT];
    /* what we owe the other side */
    u32 ack_pending;
    i64 ack_since, rx_max_time;
    u16 rx_max_token, late_token;
    u8 ack_now, late_pending;
    u64 late_pn; i64 late_time;    /* a packet so far from the newest that the usual acknowledgement can't name it gets one of its own */
    u64 owed_low;                  /* the oldest packet we have not answered yet */
    /* what we sent */
    sent *ring;
    u32 ring_mask, in_flight, flight_count, pto_count;
    u64 oldest, largest_acked;
    u8 any_acked, has_rtt, slow_start, cwnd_limited, gen_confirmed, ping_wanted, response_pending, round_over;
    i64 srtt, rttvar, latest_rtt, srtt_raw, min_rtt, min_old, min_new, min_time, min_ever, round_min_rtt;
    u32 cwnd, round_acked, round_lost;
    u64 round_end, response_token;
    float loss;
    double tokens;
    i64 tokens_time, rekey_last;
    u8 *uq; u32 uq_head, uq_tail;
    tx_stream tx[CHAN_STREAMS];
    rx_stream rx[CHAN_STREAMS];
    chan_stats n;
    i64 gap_end, gap_from;
};

static i64 max64(i64 a, i64 b) { return a > b ? a : b; }
static i64 min64(i64 a, i64 b) { return a < b ? a : b; }
static u32 pow2(u32 v, u32 lo, u32 hi) { u32 p = lo; while (p < v && p < hi) p *= 2; return p; }
static u16 token_of(const chan *c, u64 pn) { return (u16)sec_hash64(c->token_key, &pn, sizeof pn); }

void chan_defaults(chan_config *c) {
    *c = (chan_config){
        .max_message = { 64 << 10, 64 << 10, 4 << 10, 0 }, .queue_bytes = { 1 << 20, 1 << 20, 256 << 10, 80 << 20 }, .window = { 64, 64, 64, 1024 },
        .sent_ring = 256, .timeout = 10000000, .keepalive = 1000000, .ack_delay = 40000, .rekey_time = 300000000ll, .rekey_packets = 1 << 24,
    };
}

chan *chan_create(const chan_config *cfg, const sec_session *s, i64 now) {
    chan *const c = calloc(1, sizeof *c);
    if (!c) return 0;
    c->cfg = *cfg;
    c->s = *s;
    c->cfg.sent_ring = pow2(cfg->sent_ring, 64, 4096);
    c->ring = calloc(c->cfg.sent_ring, sizeof *c->ring);
    c->uq = malloc(UQ_BYTES);
    for (int i = 0; i < CHAN_STREAMS; i++) {
        c->cfg.window[i] = (u16)pow2(cfg->window[i], 16, 4096);
        c->tx[i].mask = c->cfg.window[i] - 1u;
        if (c->cfg.max_message[i] > CHAN_MAX_MESSAGE) c->cfg.max_message[i] = CHAN_MAX_MESSAGE;
    }
    if (!c->ring || !c->uq) { chan_destroy(c); return 0; }
    c->ring_mask = c->cfg.sent_ring - 1;
    sec_random(c->token_key, sizeof c->token_key);
    c->now = c->last_rx = c->last_eliciting = c->last_ping = c->tokens_time = c->rekey_last = c->min_time = now;
    c->cwnd = START_CWND; c->slow_start = 1;
    c->ping_wanted = 1;            /* the first packet already asks for an immediate answer: a first honest round trip */
    c->min_rtt = c->min_old = c->min_new = c->min_ever = c->round_min_rtt = INT64_MAX;
    return c;
}

void chan_destroy(chan *c) {
    if (!c) return;
    for (int i = 0; i < CHAN_STREAMS; i++) {
        for (tx_msg *m = c->tx[i].head, *next; m; m = next) { next = m->next; if (m->owned) free(m->data); free(m); }
        free(c->tx[i].ring);
        if (c->rx[i].ring) for (u32 k = 0; k < c->cfg.window[i]; k++) free(c->rx[i].ring[k].data);
        free(c->rx[i].ring);
        free(c->rx[i].msg);
    }
    free(c->ring); free(c->uq);
    sec_wipe(&c->s, sizeof c->s);
    free(c);
}

const sec_session *chan_session(const chan *c) { return &c->s; }
int chan_state(const chan *c) { return c->state; }
int chan_reason(const chan *c, const char **text, int *by_peer) { if (text) *text = c->text; if (by_peer) *by_peer = c->by_peer; return c->reason; }
int chan_budget(const chan *c) { return c->state == CHAN_OPEN && c->cwnd > c->in_flight ? (int)(c->cwnd - c->in_flight) : 0; }
int chan_ack_due(const chan *c) { return c->state == CHAN_OPEN && (c->ack_pending >= ACK_EVERY || c->ack_now || c->late_pending); }
void chan_malformed(chan *c) { c->n.malformed++; }
void chan_gap_reset(chan *c) { c->n.gap_longest = 0; c->n.gap_burst = 0; c->gap_end = 0; c->gap_from = c->now; }

void chan_get_stats(const chan *c, chan_stats *out) {
    *out = c->n;
    out->rtt_ms = (float)c->srtt * 1e-3f; out->rtt_var_ms = (float)c->rttvar * 1e-3f; out->rtt_raw_ms = (float)c->srtt_raw * 1e-3f;
    out->rtt_min_ms = c->min_ever == INT64_MAX ? 0 : (float)c->min_ever * 1e-3f;
    out->loss = c->loss; out->cwnd = c->cwnd; out->in_flight = c->in_flight;
    out->forged = c->s.forged; out->replayed = c->s.replayed;
    for (int i = 0; i < CHAN_STREAMS; i++) out->queued[i] = c->tx[i].bytes;
}

static void closed(chan *c, int reason, const char *text, int by_peer) {
    if (c->state == CHAN_CLOSED) return;
    c->state = CHAN_CLOSED; c->reason = reason; c->by_peer = by_peer;
    snprintf(c->text, sizeof c->text, "%s", text ? text : "");
}

/* --- wire format: one function writes and reads --- */

static void xfer_head(bitio *b, head *h) {
    bits_uint(b, &h->has_ack, 0, 1); bits_uint(b, &h->delay, 0, 127); bits_uint(b, &h->token, 0, 65535);
    if (!h->has_ack) return;
    bits_uint(b, &h->ack, 0, ~0u); bits_uint(b, &h->ack_token, 0, 65535); bits_uint(b, &h->bits, 0, ~0u);
}
static void xfer_type(bitio *b, u32 *type) { bits_uint(b, type, 0, 255); }
static void xfer_ack(bitio *b, head *h) {       /* a second acknowledgement, as a frame */
    bits_uint(b, &h->delay, 0, 255); bits_uint(b, &h->ack, 0, ~0u); bits_uint(b, &h->ack_token, 0, 65535); bits_uint(b, &h->bits, 0, ~0u);
}
static void xfer_frag(bitio *b, frag_head *f) {      /* after the type */
    bits_varint(b, &f->seq);
    if (f->type & F_MANY) bits_varint(b, &f->total);
    bits_varint(b, &f->len);
}
static void xfer_close(bitio *b, u32 *reason, char *text) { bits_uint(b, reason, 0, 255); bits_string(b, text, CHAN_TEXT); bits_align(b); }
static void xfer_token(bitio *b, u64 *token) { bits_raw(b, token, 64); }

/* --- sending: messages into fragments --- */

static int push(chan *c, int stream, tx_msg *m) {
    tx_stream *const t = &c->tx[stream];
    if (!t->ring) t->ring = calloc(t->mask + 1u, sizeof *t->ring);
    if (!t->ring) return -1;
    if (t->tail) t->tail->next = m; else t->head = m;
    t->tail = m;
    if (!t->cutting) t->cutting = m;
    t->bytes += m->len;
    c->n.messages_out++;
    return 0;
}

static int may_send(const chan *c, int stream, u32 len) {
    return c->state == CHAN_OPEN && stream >= 0 && stream < CHAN_STREAMS && len <= CHAN_MAX_MESSAGE && len <= c->cfg.queue_bytes[stream] && c->tx[stream].bytes <= c->cfg.queue_bytes[stream] - len;
}

int chan_send(chan *c, int stream, const void *data, u32 len) {
    if (!may_send(c, stream, len)) return -1;
    tx_msg *const m = malloc(sizeof *m + len);
    if (!m) return -1;
    *m = (tx_msg){ .data = (u8 *)(m + 1), .len = len };
    if (len) memcpy(m->data, data, len);
    if (push(c, stream, m)) { free(m); return -1; }
    return 0;
}

int chan_send_owned(chan *c, int stream, u8 *data, u32 len) {
    tx_msg *const m = may_send(c, stream, len) ? malloc(sizeof *m) : 0;
    if (!m) { free(data); return -1; }
    *m = (tx_msg){ .data = data, .len = len, .owned = 1 };
    if (push(c, stream, m)) { free(data); free(m); return -1; }
    return 0;
}

int chan_send_unreliable(chan *c, const void *data, u32 len, u32 tag) {
    if (c->state != CHAN_OPEN || len > CHAN_MAX_UNRELIABLE) return -1;
    if (c->uq_head == c->uq_tail) c->uq_head = c->uq_tail = 0;
    if (c->uq_tail + UQ_HEAD + len > UQ_BYTES) {
        memmove(c->uq, c->uq + c->uq_head, c->uq_tail - c->uq_head);
        c->uq_tail -= c->uq_head; c->uq_head = 0;
        if (c->uq_tail + UQ_HEAD + len > UQ_BYTES) return -1;
    }
    const u16 n = (u16)len;
    memcpy(c->uq + c->uq_tail, &n, 2); memcpy(c->uq + c->uq_tail + 2, &tag, 4);
    if (len) memcpy(c->uq + c->uq_tail + UQ_HEAD, data, len);
    c->uq_tail += UQ_HEAD + len;
    c->n.messages_out++;
    return 0;
}

int chan_sending(const chan *c, int stream, u32 *done, u32 *total) {
    const tx_msg *const m = stream >= 0 && stream < CHAN_STREAMS ? c->tx[stream].head : 0;
    if (!m) return 0;
    if (done) *done = m->acked;
    if (total) *total = m->len;
    return 1;
}

static void cut(tx_stream *t) {
    while (t->cutting && t->next - t->base <= t->mask) {
        tx_msg *const m = t->cutting;
        tx_frag *const f = &t->ring[t->next & t->mask];
        const u32 len = m->len - m->cut < CHAN_FRAGMENT ? m->len - m->cut : CHAN_FRAGMENT;
        *f = (tx_frag){ .msg = m, .off = m->cut, .len = (u16)len, .state = FRAG_WAIT };
        m->cut += len;
        f->flags = (u8)((m->cut == m->len ? F_LAST : 0) | (!f->off && m->cut < m->len ? F_MANY : 0));
        t->next++;
        if (m->cut == m->len) { m->end = t->next; t->cutting = m->next; }
    }
}

static void confirmed(tx_stream *t) {
    while (t->base < t->next && t->ring[t->base & t->mask].state == FRAG_ACKED) t->ring[t->base++ & t->mask].state = FRAG_FREE;
    if (t->resend < t->base) t->resend = t->base;
    while (t->head && t->head != t->cutting && t->head->end <= t->base) {
        tx_msg *const m = t->head;
        t->head = m->next;
        if (!t->head) t->tail = 0;
        t->bytes -= m->len;
        if (m->owned) free(m->data);
        free(m);
    }
}

/* --- what became of the packets we sent --- */

static void rtt_sample(chan *c, i64 raw, i64 stated) {
    if (raw < 1) raw = 1;
    /* The lowest of the last one to two minutes is what the path can do when nothing queues */
    if (c->now - c->min_time > 60000000) { c->min_old = c->min_new; c->min_new = raw; c->min_time = c->now; }
    else c->min_new = min64(c->min_new, raw);
    c->min_rtt = min64(c->min_old, c->min_new);
    c->min_ever = min64(c->min_ever, raw);
    /* The other side says how long it sat on the answer. That is believed up to a limit, and never so far that the
     * result drops below what was really measured at best: claiming a delay can't make anybody look faster than that. */
    const i64 delay = min64(stated, ACK_TRUST), rtt = raw - delay >= c->min_rtt ? raw - delay : raw;
    c->latest_rtt = rtt;
    c->round_min_rtt = min64(c->round_min_rtt, raw);
    if (!c->has_rtt) { c->srtt = rtt; c->rttvar = rtt / 2; c->srtt_raw = raw; c->has_rtt = 1; return; }
    c->rttvar = (3 * c->rttvar + (c->srtt > rtt ? c->srtt - rtt : rtt - c->srtt)) / 4;
    c->srtt = (7 * c->srtt + rtt) / 8;
    c->srtt_raw = (7 * c->srtt_raw + raw) / 8;
}

/* Once per round trip. Loss takes away half the share that was lost, so a few percent of random loss leave room to work.
 * Otherwise the window follows the rule of FAST TCP: it settles where QUEUE_TARGET bytes of ours wait in the path's queue,
 * which is seen as delay over the lowest round trip, long before a queue overflows. Delay below SLACK is not held against
 * the path: that much comes from the two ends looking at their sockets only once per frame. */
static void round_done(chan *c) {
    const u32 total = c->round_acked + c->round_lost, top = c->cfg.sent_ring / 2 * MSS;
    const float loss = total ? (float)c->round_lost / (float)total : 0;
    const int timed = c->round_min_rtt != INT64_MAX && c->min_rtt != INT64_MAX;
    const i64 base = timed ? max64(c->min_rtt, BASE_FLOOR) : 1, seen = timed ? max64(c->round_min_rtt - SLACK, base) : 1;
    const int queueing = seen > base + base / 4;
    double cwnd = c->cwnd;
    c->loss += (loss - c->loss) * 0.125f;
    cwnd -= cwnd * (double)loss / 2;
    if (queueing || loss >= 0.05f) c->slow_start = 0;
    if (c->slow_start) { if (c->cwnd_limited) cwnd *= 2; }
    else if (timed) {
        const double target = cwnd * (double)base / (double)seen + QUEUE_TARGET;
        if (target < cwnd || c->cwnd_limited) cwnd = (cwnd + target) / 2;
    }
    c->cwnd = cwnd < MIN_CWND ? MIN_CWND : cwnd > top ? top : (u32)cwnd;
    c->round_end = c->s.tx_pn;
    c->round_acked = c->round_lost = 0;
    c->round_min_rtt = INT64_MAX;
    c->cwnd_limited = c->round_over = 0;
}

static void retire(chan *c, sent *r, int delivered) {
    for (int i = 0; i < r->refs; i++) {
        tx_stream *const t = &c->tx[r->stream[i]];
        const u64 seq = r->seq[i];
        if (seq < t->base || seq >= t->next) continue;
        tx_frag *const f = &t->ring[seq & t->mask];
        if (delivered && f->state != FRAG_ACKED) { f->state = FRAG_ACKED; f->msg->acked += f->len; }
        else if (!delivered && f->state == FRAG_FLIGHT && f->pn == r->pn) { f->state = FRAG_AGAIN; if (seq < t->resend) t->resend = seq; }
    }
    if (delivered) for (int i = 0; i < r->refs; i++) confirmed(&c->tx[r->stream[i]]);
    c->in_flight -= r->bytes; c->flight_count--;
    if (delivered) { c->n.tx_acked++; c->round_acked++; c->pto_count = 0; if (r->pn >= c->round_end) c->round_over = 1; }
    else { c->n.tx_lost++; c->round_lost++; }
    const u8 tags = r->tags;
    u32 tag[CHAN_TAGS];
    memcpy(tag, r->tag, sizeof tag);
    r->used = 0;
    if (c->cfg.hooks.verdict) for (int i = 0; i < tags; i++) c->cfg.hooks.verdict(c->cfg.hooks.ctx, tag[i], delivered);
}

static sent *find(chan *c, u64 pn) { sent *const r = &c->ring[pn & c->ring_mask]; return r->used && r->pn == pn ? r : 0; }

static void detect_loss(chan *c) {
    if (!c->any_acked) return;
    /* Lost: a later packet was confirmed and this one has had its time, which includes the time the other side may sit
     * on an answer. How far behind it is does not matter: the other side names latecomers one by one. */
    const i64 wait = max64(max64(5 * max64(c->srtt, c->latest_rtt) / 4, c->srtt + 4 * c->rttvar), 1000) + c->cfg.ack_delay;
    while (c->oldest < c->s.tx_pn && !find(c, c->oldest)) c->oldest++;
    for (u64 pn = c->oldest; pn < c->largest_acked; pn++) {
        sent *const r = find(c, pn);
        if (r && c->now - r->time > wait) retire(c, r, 0);
    }
    if (c->round_over) round_done(c);
}

static int take_ack(chan *c, const head *h) {
    /* The full number lies closest to the last one we sent; one we never sent can't be acknowledged */
    if (!c->s.tx_pn) return -1;
    const u64 last = c->s.tx_pn - 1;
    u64 largest = (last & ~0xffffffffull) | h->ack;
    if (largest > last && largest >> 32) largest -= 1ull << 32;
    if (largest > last) return -1;
    /* Every packet carries two bytes that can't be known without having received it. The acknowledgement has to repeat
     * them: nobody can confirm, and so appear to have received, a packet early. */
    if (h->ack_token != token_of(c, largest)) return -1;
    if (!c->any_acked || largest > c->largest_acked) { c->largest_acked = largest; c->any_acked = 1; }
    if (largest >= c->s.tx_gen_first) c->gen_confirmed = 1;
    sent *r = find(c, largest);
    if (r) { rtt_sample(c, c->arrival - r->time, (i64)h->delay << ACK_SHIFT); retire(c, r, 1); }
    for (u32 i = 0; i < 32 && i < largest; i++) if (h->bits >> i & 1 && (r = find(c, largest - 1 - i))) retire(c, r, 1);
    return 0;
}

/* --- receiving --- */

static void deliver(chan *c, int stream, u8 *data, u32 len, int heap) {
    c->n.messages_in++;
    const int kept = c->cfg.hooks.message ? c->cfg.hooks.message(c->cfg.hooks.ctx, stream, data, len, heap) : 0;
    if (heap && !kept) free(data);
}

static void drop_message(chan *c, rx_stream *r) { free(r->msg); r->msg = 0; r->assembling = 0; c->n.malformed++; }

/* The next fragment in order */
static void consume(chan *c, int stream, u32 flags, u32 total, const u8 *data, u32 len) {
    rx_stream *const r = &c->rx[stream];
    if (!r->assembling) {
        if ((flags & F_LAST) && !(flags & F_MANY)) { deliver(c, stream, (u8 *)data, len, 0); return; }
        if (!(flags & F_MANY) || (flags & F_LAST) || total <= len || total > c->cfg.max_message[stream]) { c->n.malformed++; return; }
        /* Room is made as the bytes come in, not by the size the sender announces */
        r->msg_cap = total < 4 * CHAN_FRAGMENT ? total : 4 * CHAN_FRAGMENT;
        r->msg = malloc(r->msg_cap);
        if (!r->msg) { c->n.malformed++; return; }
        r->msg_total = total; r->msg_len = 0; r->assembling = 1;
    } else if ((flags & F_MANY) || len > r->msg_total - r->msg_len || ((flags & F_LAST) != 0) != (r->msg_len + len == r->msg_total)) { drop_message(c, r); return; }
    if (r->msg_len + len > r->msg_cap) {
        const u32 want = r->msg_cap > r->msg_total / 2 ? r->msg_total : r->msg_cap * 2;
        u8 *const grown = realloc(r->msg, want);
        if (!grown) { drop_message(c, r); return; }
        r->msg = grown; r->msg_cap = want;
    }
    memcpy(r->msg + r->msg_len, data, len);
    r->msg_len += len;
    if (c->cfg.hooks.progress) c->cfg.hooks.progress(c->cfg.hooks.ctx, stream, r->msg_len, r->msg_total);
    if (!(flags & F_LAST)) return;
    u8 *const whole = r->msg;
    r->msg = 0; r->assembling = 0;
    deliver(c, stream, whole, r->msg_len, 1);
}

static int take_fragment(chan *c, bitio *b, u32 type) {
    frag_head f = { .type = type };
    const int stream = (int)(type & 3);
    rx_stream *const r = &c->rx[stream];
    xfer_frag(b, &f);
    if (b->bad || f.len > CHAN_FRAGMENT || f.total > CHAN_MAX_MESSAGE) return -1;
    const u8 *const data = bits_view(b, (size_t)f.len);
    if (!data || !c->cfg.max_message[stream]) return -1;
    if (f.seq < r->next) { c->n.rx_duplicates++; return 0; }
    if (f.seq - r->next >= c->cfg.window[stream]) return -1;     /* the sender may not run that far ahead */
    if (f.seq == r->next) {
        consume(c, stream, type, (u32)f.total, data, (u32)f.len);
        r->next++;
        for (rx_frag *held; r->ring && (held = &r->ring[r->next & (c->cfg.window[stream] - 1u)])->used; r->next++) {
            consume(c, stream, held->flags, held->total, held->data, held->len);
            free(held->data);
            *held = (rx_frag){ 0 };
        }
        return 0;
    }
    if (!r->ring && !(r->ring = calloc(c->cfg.window[stream], sizeof *r->ring))) return 0;
    rx_frag *const held = &r->ring[f.seq & (c->cfg.window[stream] - 1u)];
    if (held->used) { c->n.rx_duplicates++; return 0; }
    held->data = malloc(f.len ? (size_t)f.len : 1);
    if (!held->data) return 0;
    memcpy(held->data, data, (size_t)f.len);
    *held = (rx_frag){ .data = held->data, .total = (u32)f.total, .len = (u16)f.len, .flags = (u8)type, .used = 1 };
    return 0;
}

/* Returns 1 if the frames ask for an acknowledgement, -1 if they break the rules */
static int take_frames(chan *c, bitio *b) {
    int eliciting = 0;
    while (!b->bad && b->at < b->end) {
        u32 type = 0, reason = 0;
        u64 token = 0, len = 0;
        char text[CHAN_TEXT];
        xfer_type(b, &type);
        if (type >= F_STREAM && type < F_STREAM + 16) { if (take_fragment(c, b, type)) return -1; eliciting = 1; continue; }
        switch (type) {
        case F_ACK: {
            head more = { 0 };
            xfer_ack(b, &more);
            if (b->bad || more.delay > 127 || take_ack(c, &more)) return -1;
            break;
        }
        case F_PING: eliciting = 1; c->ack_now = 1; break;          /* answered at once: that is the round trip measurement without any waiting in it */
        case F_CLOSE:
            xfer_close(b, &reason, text);
            if (b->bad) return -1;
            closed(c, reason < NET_REASONS && reason ? (int)reason : NET_CLOSED, text, 1);
            return 0;
        case F_CHALLENGE: case F_RESPONSE:
            xfer_token(b, &token);
            if (b->bad) return -1;
            if (type == F_CHALLENGE) { c->response_pending = 1; c->response_token = token; }
            if (c->cfg.hooks.path) c->cfg.hooks.path(c->cfg.hooks.ctx, type == F_RESPONSE, token);
            eliciting = 1;
            break;
        case F_UNRELIABLE: {
            bits_varint(b, &len);
            const u8 *const data = len <= CHAN_MAX_UNRELIABLE ? bits_view(b, (size_t)len) : 0;
            if (!data) return -1;
            deliver(c, CHAN_UNRELIABLE, (u8 *)data, (u32)len, 0);
            eliciting = 1;
            break;
        }
        default: return -1;
        }
        if (c->state == CHAN_CLOSED) return 0;
    }
    return b->bad ? -1 : eliciting;
}

int chan_receive(chan *c, i64 now, const u8 *pkt, int len) {
    u8 plain[SEC_MAX_PLAIN];
    u64 pn = 0;
    if (c->state == CHAN_CLOSED) return -1;
    const u64 expected = c->s.rx_any ? c->s.rx_max + 1 : 0;
    const u32 owed = c->ack_pending;
    const u16 newest_token = c->rx_max_token;
    const i64 newest_time = c->rx_max_time;
    const int n = sec_open(&c->s, pkt, len, plain, &pn);
    if (n < 0) return -1;
    if (now > c->now) c->now = now;
    c->arrival = now;                                            /* when it reached the socket, which may be before we last looked */
    /* The longest silence, and how much came right after it: a held-back connection lets go of everything at once */
    const i64 gap = c->now - max64(c->last_rx, c->gap_from);
    if (c->n.rx_packets && gap > c->n.gap_longest) { c->n.gap_longest = gap; c->n.gap_burst = 1; c->gap_end = c->now; }
    else if (c->gap_end && c->now - c->gap_end <= BURST_WINDOW) c->n.gap_burst++;
    c->last_rx = c->now;
    c->n.rx_packets++; c->n.rx_bytes += (u64)len;
    if (c->state != CHAN_OPEN) return 0;                         /* we are leaving: nothing more is taken in */

    head h = { 0 };
    bitio b = bits_reader(plain, (size_t)n);
    xfer_head(&b, &h);
    if (b.bad) { c->n.malformed++; return 0; }
    if (pn == c->s.rx_max) { c->rx_max_time = c->now; c->rx_max_token = (u16)h.token; }
    if (h.has_ack && take_ack(c, &h)) { c->n.malformed++; return 0; }
    const int result = take_frames(c, &b);
    if (result < 0) c->n.malformed++;
    if (c->state == CHAN_OPEN) detect_loss(c);                   /* only now: everything this packet confirms has been taken in */
    if (c->state != CHAN_OPEN) return 0;
    /* An acknowledgement names the newest packet and the 32 before it. Whatever we owe an answer for must be named
     * before it drops out of that reach, or the sender takes it for lost. */
    if (owed && pn >= expected && pn - c->owed_low > 32 && !c->late_pending) {
        /* a jump ahead: one more acknowledgement, counted from the newest before the jump */
        c->late_pn = expected - 1; c->late_token = newest_token; c->late_time = newest_time; c->late_pending = 1;
    }
    if (result) {                                                /* what came before a broken frame was taken and wants its answer too */
        if (!c->ack_pending++) { c->ack_since = c->now; c->owed_low = pn; }
        else if (pn < c->owed_low) c->owed_low = pn;
        if (pn != expected) c->ack_now = 1;                      /* out of turn: something is missing or came late, the sender should know at once */
        if (c->s.rx_max - pn > 32) { c->late_pn = pn; c->late_token = (u16)h.token; c->late_time = c->now; c->late_pending = 1; }   /* a latecomer gets its own */
    }
    if (c->ack_pending && c->s.rx_max - c->owed_low >= 24) c->ack_now = 1;   /* drifting out of reach while we wait */
    return 0;
}

/* --- building packets --- */

static void write_head(chan *c, bitio *b, u64 pn, int with_ack) {
    head h = { .token = token_of(c, pn) };
    const i64 held = (c->now - c->rx_max_time) >> ACK_SHIFT;
    /* An old acknowledgement repeated long after says nothing new, and its age no longer fits the field: the other side
     * would take the wait for a slow path. So it is repeated only while its age can be told. */
    if (with_ack && c->s.rx_any && (c->ack_pending || held < 127)) {
        h.has_ack = 1;
        h.delay = held > 127 ? 127 : held < 0 ? 0 : (u32)held;
        h.ack = (u32)c->s.rx_max;
        h.ack_token = c->rx_max_token;
        for (u32 i = 0; i < 32 && i < c->s.rx_max; i++) if (sec_received(&c->s, c->s.rx_max - 1 - i)) h.bits |= 1u << i;
    }
    xfer_head(b, &h);
}

static int count_sent(chan *c, int len) { c->n.tx_packets++; c->n.tx_bytes += (u64)len; return len; }
/* How long to wait for an answer before asking again */
static i64 patience(const chan *c) { return (c->has_rtt ? c->srtt + max64(4 * c->rttvar, 1000) + ACK_TRUST : FIRST_PTO) << (c->pto_count < 6 ? c->pto_count : 6); }

static void tick(chan *c, i64 now) {
    if (now > c->now) c->now = now;
    if (c->state != CHAN_OPEN) return;
    if (c->now - c->last_rx > c->cfg.timeout) { closed(c, NET_TIMEOUT, "", 0); return; }
    detect_loss(c);
    /* Our key moves on by time or by use, but only after the other side has seen the current one: it follows one step at a time */
    if (c->gen_confirmed && (c->now - c->rekey_last >= c->cfg.rekey_time || c->s.tx_pn - c->s.tx_gen_first >= c->cfg.rekey_packets)) {
        sec_rekey(&c->s);
        c->rekey_last = c->now; c->gen_confirmed = 0;
    }
    if (c->cfg.max_rate) {
        const double top = c->cfg.max_rate / 10.0 + CHAN_FRAGMENT;
        c->tokens += (double)c->cfg.max_rate * (double)(c->now - c->tokens_time) * 1e-6;
        if (c->tokens > top) c->tokens = top;
    }
    c->tokens_time = c->now;
}

static int waiting(const tx_frag *f) { return f->state == FRAG_WAIT || f->state == FRAG_AGAIN; }

int chan_pack(chan *c, i64 now, u8 *out) {
    u8 plain[SEC_MAX_PLAIN];
    u32 type;
    tick(c, now);
    if (c->state == CHAN_CLOSED) return 0;
    const u64 pn = c->s.tx_pn;
    bitio b = bits_writer(plain, sizeof plain);
    if (c->state == CHAN_CLOSING) {
        u32 reason = (u32)c->reason;
        if (c->now < c->close_next) return 0;
        type = F_CLOSE;
        write_head(c, &b, pn, 0);
        xfer_type(&b, &type); xfer_close(&b, &reason, c->text);
        c->close_next = c->now + 40000ll * ++c->close_sends;
        if (c->close_sends >= CLOSE_SENDS) c->state = CHAN_CLOSED;
        return count_sent(c, sec_seal(&c->s, plain, (int)bits_size(&b), out, 0));
    }

    sent rec = { .pn = pn, .time = c->now, .used = 1 };
    int frames = 0, extra = 0;
    write_head(c, &b, pn, 1);
    if (c->late_pending) {
        /* An acknowledgement of its own for that packet and the 32 before it, in the same packet as the usual one */
        const i64 held = (c->now - c->late_time) >> ACK_SHIFT;
        head h = { .delay = held > 127 ? 127 : held < 0 ? 0 : (u32)held, .ack = (u32)c->late_pn, .ack_token = c->late_token };
        for (u32 i = 0; i < 32 && i < c->late_pn; i++) if (sec_received(&c->s, c->late_pn - 1 - i)) h.bits |= 1u << i;
        type = F_ACK; xfer_type(&b, &type); xfer_ack(&b, &h);
        c->late_pending = 0; extra = 1;
    }
    if (c->response_pending) { type = F_RESPONSE; xfer_type(&b, &type); xfer_token(&b, &c->response_token); c->response_pending = 0; frames++; }
    const int probe = c->flight_count && c->now - c->last_eliciting >= patience(c);
    if (probe || c->ping_wanted || c->now - c->last_ping >= c->cfg.keepalive) {
        type = F_PING; xfer_type(&b, &type);
        c->ping_wanted = 0; c->last_ping = c->now; frames++;
        if (probe) c->pto_count++;
    }
    /* What must go now or never comes first, whatever the path is believed to carry */
    while (c->uq_head < c->uq_tail) {
        const bitio before = b;
        u16 n;
        u32 tag;
        memcpy(&n, c->uq + c->uq_head, 2); memcpy(&tag, c->uq + c->uq_head + 2, 4);
        if (tag && rec.tags == CHAN_TAGS) break;
        u64 len = n;
        type = F_UNRELIABLE;
        xfer_type(&b, &type); bits_varint(&b, &len); bits_bytes(&b, c->uq + c->uq_head + UQ_HEAD, n);
        if (b.bad) { b = before; break; }
        if (tag) rec.tag[rec.tags++] = tag;
        c->uq_head += UQ_HEAD + n;
        frames++;
    }
    /* Then reliable fragments, the lowest stream first, as far as the path and the cap allow */
    for (int st = 0, full = 0; st < CHAN_STREAMS && !full; st++) {
        tx_stream *const t = &c->tx[st];
        if (!t->ring) continue;
        cut(t);
        for (u64 seq = t->resend; seq < t->next; seq++) {
            tx_frag *const f = &t->ring[seq & t->mask];
            if (!waiting(f)) continue;
            if (c->in_flight && c->in_flight + bits_size(&b) + f->len > c->cwnd) c->cwnd_limited = 1;
            if (rec.refs == MAX_REFS || (c->in_flight && c->in_flight + bits_size(&b) + f->len > c->cwnd) || (c->cfg.max_rate && c->tokens < f->len)) { full = 1; break; }
            const bitio before = b;
            frag_head fh = { .type = (u32)(F_STREAM | st | f->flags), .seq = seq, .total = f->msg->len, .len = f->len };
            xfer_type(&b, &fh.type); xfer_frag(&b, &fh); bits_bytes(&b, f->msg->data + f->off, f->len);
            if (b.bad) { b = before; full = 1; break; }
            if (f->state == FRAG_AGAIN) c->n.resent++;
            f->state = FRAG_FLIGHT; f->pn = pn;
            rec.stream[rec.refs] = (u8)st; rec.seq[rec.refs++] = seq;
            c->tokens -= f->len;
            frames++;
        }
        while (t->resend < t->next && !waiting(&t->ring[t->resend & t->mask])) t->resend++;
    }
    if (!frames && !extra && !(c->ack_pending && (c->ack_now || c->ack_pending >= ACK_EVERY || c->now - c->ack_since >= c->cfg.ack_delay))) return 0;

    const int len = sec_seal(&c->s, plain, (int)bits_size(&b), out, 0);
    c->ack_pending = 0; c->ack_now = 0;
    if (frames) {
        /* Only packets that carry something are remembered and expect an answer; bare acknowledgements are not */
        sent *const slot = &c->ring[pn & c->ring_mask];
        if (slot->used) retire(c, slot, 0);              /* a whole ring older and still unanswered */
        rec.bytes = (u16)len;
        *slot = rec;
        c->in_flight += (u32)len; c->flight_count++;
        c->last_eliciting = c->now;
    }
    return count_sent(c, len);
}

void chan_ping(chan *c) { c->ping_wanted = 1; }

static void clean_text(char *out, const char *text) {
    u8 scratch[CHAN_TEXT + 8];
    bitio b = bits_writer(scratch, sizeof scratch);
    snprintf(out, CHAN_TEXT, "%s", text ? text : "");
    bits_string(&b, out, CHAN_TEXT);
    if (b.bad) out[0] = 0;                               /* not text we could send */
}

void chan_close(chan *c, i64 now, int reason, const char *text) {
    if (c->state != CHAN_OPEN) return;
    if (now > c->now) c->now = now;
    c->state = CHAN_CLOSING; c->reason = reason; c->by_peer = 0;
    c->close_sends = 0; c->close_next = c->now;
    clean_text(c->text, text);
}

int chan_close_packet(sec_session *s, int reason, const char *text, u8 *out) {
    u8 plain[CHAN_TEXT + 16];
    char clean[CHAN_TEXT];
    head h = { 0 };
    u32 type = F_CLOSE, why = (u32)reason;
    bitio b = bits_writer(plain, sizeof plain);
    clean_text(clean, text);
    xfer_head(&b, &h); xfer_type(&b, &type); xfer_close(&b, &why, clean);
    return sec_seal(s, plain, (int)bits_size(&b), out, 0);
}

int chan_probe(chan *c, i64 now, u64 token, u8 *out) {
    u8 plain[32];
    u32 type = F_CHALLENGE;
    if (now > c->now) c->now = now;
    if (c->state != CHAN_OPEN) return 0;
    bitio b = bits_writer(plain, sizeof plain);
    write_head(c, &b, c->s.tx_pn, 0);                    /* as small as it gets: it goes to an address that has proved nothing */
    xfer_type(&b, &type); xfer_token(&b, &token);
    return count_sent(c, sec_seal(&c->s, plain, (int)bits_size(&b), out, 0));
}

void chan_path_changed(chan *c) {
    c->has_rtt = 0; c->srtt = c->rttvar = c->latest_rtt = c->srtt_raw = 0;
    c->min_rtt = c->min_old = c->min_new = c->round_min_rtt = INT64_MAX;
    c->min_time = c->now;
    c->cwnd = START_CWND; c->slow_start = 1; c->pto_count = 0;
}
