/* Compact encoding for the network. One call both writes and reads, like xfer_* in save.c, so the two can't drift apart.
 * Bits are packed lowest first. Every read is checked: past the end, or a value outside its range, sets `bad`,
 * hands out the lowest allowed value and turns all later calls into no-ops. Nothing here allocates or loops by a number from the data. */
#pragma once
#include "core/base.h"

typedef struct bitio {
    u8 *data;
    u64 at, end;                   /* in bits */
    u8 writing, bad;
} bitio;

static inline bitio bits_writer(void *buf, size_t bytes) { return (bitio){ .data = buf, .end = (u64)bytes * 8, .writing = 1 }; }
static inline bitio bits_reader(const void *buf, size_t bytes) { return (bitio){ .data = (u8 *)buf, .end = (u64)bytes * 8 }; } /* never written through */
static inline size_t bits_size(const bitio *b) { return (size_t)((b->at + 7) / 8); }                                    /* used so far */
static inline size_t bits_left(const bitio *b) { return (size_t)((b->end - b->at) / 8); }                                /* whole bytes */

void bits_raw(bitio *b, u64 *v, int n);                          /* n bits, 0..64 */
void bits_flag(bitio *b, u32 *v);                                /* 0 or 1 */
void bits_uint(bitio *b, u32 *v, u32 lo, u32 hi);                /* lo..hi, as few bits as the range needs */
void bits_int(bitio *b, i32 *v, i32 lo, i32 hi);
void bits_varint(bitio *b, u64 *v);                              /* 8 bits per 7 of value, small numbers stay small */
void bits_svarint(bitio *b, i64 *v);
void bits_float(bitio *b, float *v);                             /* 32 bits. NaN and infinity never come out */
void bits_quant(bitio *b, float *v, float lo, float hi, int n);  /* lo..hi in n bits (1..24). Out of range is clamped */
void bits_angle(bitio *b, float *v, int n);                      /* radians, any turn count in, [-pi, pi) out */
void bits_vec3(bitio *b, vec3 *v, float lo, float hi, int n);    /* each axis lo..hi in n bits */
void bits_dir(bitio *b, vec3 *v, int n);                         /* unit vector in 2n bits (octahedron) */
void bits_align(bitio *b);                                       /* to the next whole byte, the gap is zero */
void bits_bytes(bitio *b, void *p, size_t n);                    /* exactly n bytes */
const u8 *bits_view(bitio *b, size_t n);                         /* reading, on a byte boundary: n bytes in place, without a copy. 0 if they are not there */
void bits_blob(bitio *b, void *p, u32 *n, u32 max);              /* length 0..max, then bytes. p holds max */
void bits_string(bitio *b, char *s, size_t cap);                 /* UTF-8 without control characters, always terminated. Too long is cut when writing */

/* Against a baseline both sides have: one bit when nothing changed, a short form for small steps. */
void bits_delta_uint(bitio *b, u32 *v, u32 base, u32 lo, u32 hi);
void bits_delta_quant(bitio *b, float *v, float base, float lo, float hi, int n);
void bits_delta_angle(bitio *b, float *v, float base, int n);
void bits_delta_vec3(bitio *b, vec3 *v, vec3 base, float lo, float hi, int n);

/* What the other side will hold after bits_quant / bits_angle, e.g. to predict with the same numbers. */
float bits_snap(float v, float lo, float hi, int n);
float bits_snap_angle(float v, int n);

/* For struct fields of any integer type */
#define BITS_UINT(b, field, lo, hi) do { u32 v_ = (u32)(field); bits_uint(b, &v_, lo, hi); (field) = (typeof(field))v_; } while (0)
#define BITS_INT(b, field, lo, hi) do { i32 v_ = (i32)(field); bits_int(b, &v_, lo, hi); (field) = (typeof(field))v_; } while (0)
#define BITS_FLAG(b, field) do { u32 v_ = (field) != 0; bits_flag(b, &v_); (field) = (typeof(field))v_; } while (0)
#define BITS_VARINT(b, field) do { u64 v_ = (u64)(field); bits_varint(b, &v_); (field) = (typeof(field))v_; if ((u64)(field) != v_) (b)->bad = 1; } while (0)
