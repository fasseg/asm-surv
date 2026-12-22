/* What travels inside the protected packets of one connection: acknowledgements, unreliable messages, several ordered
 * reliable streams that don't hold each other up, large messages in fragments, keepalive, a clean goodbye.
 * No socket and no clock in here either: packets and the time are handed in. Wire format in docs/net_protocol.md. */
#pragma once
#include "net/secure.h"

enum {
    CHAN_STREAMS = 4,
    CHAN_HEADER = 13,                                   /* of the 1175 bytes a packet protects */
    CHAN_MAX_UNRELIABLE = SEC_MAX_PLAIN - CHAN_HEADER - 3,
    CHAN_FRAGMENT = 1100,                               /* a reliable message is cut into pieces of this size */
    CHAN_MAX_MESSAGE = 64 << 20,
    CHAN_TAGS = 4,                                      /* tagged messages per packet */
    CHAN_TEXT = 96,
    CHAN_UNRELIABLE = -1,                               /* "stream" of unreliable messages in the message hook */
};
enum { CHAN_OPEN, CHAN_CLOSING, CHAN_CLOSED };

typedef struct chan_hooks {
    void *ctx;
    /* A message arrived. Valid during the call only, unless heap is set and the hook returns 1: then the block is the hook's to free. */
    int (*message)(void *ctx, int stream, u8 *data, u32 len, int heap);
    /* The fate of the packet that carried an unreliable message sent with a tag. Each tag gets exactly one verdict.
     * "Delivered" is only said when the other side confirmed it; "lost" can be wrong when the confirmation itself got lost. */
    void (*verdict)(void *ctx, u32 tag, int delivered);
    void (*progress)(void *ctx, int stream, u32 have, u32 total);   /* of a message that arrives in many fragments */
    void (*path)(void *ctx, int response, u64 token);               /* a path challenge or its answer arrived */
} chan_hooks;

typedef struct chan_config {
    u32 max_message[CHAN_STREAMS];   /* largest message taken per stream. 0 = that stream takes nothing */
    u32 queue_bytes[CHAN_STREAMS];   /* what may wait to be sent per stream; beyond it chan_send refuses */
    u16 window[CHAN_STREAMS];        /* fragments under way per stream. Power of two, the same on both sides */
    u32 sent_ring;                   /* packets under way that are tracked. Power of two */
    i64 timeout, keepalive, ack_delay;   /* microseconds */
    u32 max_rate;                    /* bytes per second of reliable data, 0 = whatever the path carries */
    i64 rekey_time; u64 rekey_packets;
    chan_hooks hooks;
} chan_config;
void chan_defaults(chan_config *c);

/* Plain numbers for whoever judges a connection. The times are measured here, from our own packet numbers; see the
 * document for what the other side can and cannot bend. */
typedef struct chan_stats {
    float rtt_ms, rtt_var_ms;        /* smoothed round trip and its variation; the other side's stated answering delay (at most 65 ms) is taken off */
    float rtt_min_ms, rtt_raw_ms;    /* lowest ever measured, and smoothed without taking anything off: can only look slower than the truth */
    float loss;                      /* share of our packets that did not arrive, smoothed, 0..1 */
    u32 cwnd, in_flight;             /* bytes */
    u64 tx_packets, tx_bytes, rx_packets, rx_bytes, tx_acked, tx_lost, resent;
    u64 messages_out, messages_in, rx_duplicates;
    u64 malformed;                   /* genuine packets (right key) whose content broke the rules */
    u64 forged, replayed;            /* packets that were not genuine */
    i64 gap_longest;                 /* longest silence between two genuine packets, microseconds */
    u32 gap_burst;                   /* packets that came within 100 ms after that silence ended */
    u32 queued[CHAN_STREAMS];        /* bytes waiting or unconfirmed */
} chan_stats;

typedef struct chan chan;
chan *chan_create(const chan_config *cfg, const sec_session *s, i64 now);
void chan_destroy(chan *c);
int chan_send(chan *c, int stream, const void *data, u32 len);            /* reliable, in order within the stream. 0 taken, -1 refused */
int chan_send_owned(chan *c, int stream, u8 *data, u32 len);              /* the same without a copy: takes a malloc'ed block, also when it refuses */
int chan_send_unreliable(chan *c, const void *data, u32 len, u32 tag);    /* goes out with the next packet or never. tag 0 = no verdict wanted */
int chan_receive(chan *c, i64 now, const u8 *pkt, int len);               /* 0 genuine, -1 not ours, forged or seen before */
int chan_pack(chan *c, i64 now, u8 *out);                                 /* next packet to put on the wire (up to 1200 bytes), 0 = none for now */
void chan_ping(chan *c);                                                  /* the next packet asks for an answer */
int chan_ack_due(const chan *c);                                          /* an answer should leave right away: call chan_pack before the next chan_receive */
int chan_budget(const chan *c);                                           /* bytes the path is believed to take right now */
void chan_close(chan *c, i64 now, int reason, const char *text);          /* says goodbye a few times, then CHAN_CLOSED */
int chan_state(const chan *c);
int chan_reason(const chan *c, const char **text, int *by_peer);
void chan_get_stats(const chan *c, chan_stats *out);
void chan_gap_reset(chan *c);                                             /* start measuring the longest silence afresh */
void chan_malformed(chan *c);                                             /* the game could not decode a message: counted with ours */
int chan_sending(const chan *c, int stream, u32 *done, u32 *total);       /* the reliable message now leaving on that stream. 0 = none */
int chan_probe(chan *c, i64 now, u64 token, u8 *out);                     /* a packet that asks "are you really there?", for an address not yet trusted */
void chan_path_changed(chan *c);                                          /* new path: forget what was learned about the old one */
int chan_close_packet(sec_session *s, int reason, const char *text, u8 *out); /* a goodbye without a channel, e.g. "wrong password" */
const sec_session *chan_session(const chan *c);
