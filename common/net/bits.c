#include "net/bits.h"

#define TWO_PI 6.283185307179586

/* --- raw bits --- */

static int room(bitio *b, u64 n) {
    if (b->bad) return 0;
    if (n > b->end - b->at) { b->bad = 1; return 0; }
    return 1;
}

static void put(bitio *b, u64 v, int n) {
    u64 at = b->at;
    while (n > 0) {
        const int shift = (int)(at & 7), take = mini(8 - shift, n);
        const u32 mask = ((1u << take) - 1) << shift;
        u8 *const p = &b->data[at >> 3];
        /* A byte's first write clears its upper bits, so the output never depends on what the buffer held */
        *p = (u8)(((shift ? *p : 0) & ~mask) | ((u32)(v << shift) & mask));
        v >>= take; at += (u64)take; n -= take;
    }
    b->at = at;
}

static u64 get(bitio *b, int n) {
    u64 at = b->at, v = 0;
    for (int got = 0; got < n;) {
        const int shift = (int)(at & 7), take = mini(8 - shift, n - got);
        v |= (u64)((b->data[at >> 3] >> shift) & ((1u << take) - 1)) << got;
        at += (u64)take; got += take;
    }
    b->at = at;
    return v;
}

void bits_raw(bitio *b, u64 *v, int n) {
    if (n < 0 || n > 64) { b->bad = 1; n = 0; }
    const u64 mask = n == 64 ? ~0ull : (1ull << n) - 1;
    if (!room(b, (u64)n)) { if (!b->writing) *v = 0; return; }
    if (b->writing) { if (*v & ~mask) b->bad = 1; put(b, *v & mask, n); }
    else *v = get(b, n);
}

static int width(u32 span) { return span ? 32 - __builtin_clz(span) : 0; }

void bits_flag(bitio *b, u32 *v) { bits_uint(b, v, 0, 1); }

void bits_uint(bitio *b, u32 *v, u32 lo, u32 hi) {
    if (hi < lo) { b->bad = 1; hi = lo; }
    const u32 span = hi - lo;
    u64 raw = 0;
    if (b->writing) {
        if (*v < lo || *v > hi) { b->bad = 1; return; }  /* a mistake of the caller: better no packet than a wrong one */
        raw = *v - lo;
    }
    bits_raw(b, &raw, width(span));
    if (b->writing) return;
    if (raw > span) { b->bad = 1; raw = 0; }
    *v = b->bad ? lo : lo + (u32)raw;
}

void bits_int(bitio *b, i32 *v, i32 lo, i32 hi) {
    if (hi < lo) { b->bad = 1; hi = lo; }
    if (b->writing && (*v < lo || *v > hi)) { b->bad = 1; return; }
    u32 raw = (u32)*v - (u32)lo;
    bits_uint(b, &raw, 0, (u32)hi - (u32)lo);
    if (!b->writing) *v = (i32)((u32)lo + raw);
}

void bits_varint(bitio *b, u64 *v) {
    if (b->writing) {
        u64 rest = *v;
        do {
            u64 group = (rest & 127) | (rest > 127 ? 128 : 0);
            bits_raw(b, &group, 8);
            rest >>= 7;
        } while (rest);
        return;
    }
    u64 out = 0;
    for (int i = 0; i < 10; i++) {
        u64 group = 0;
        bits_raw(b, &group, 8);
        if (b->bad) break;
        if (i == 9 && group > 1) { b->bad = 1; break; }           /* more than 64 bits */
        out |= (group & 127) << (7 * i);
        if (!(group & 128)) {
            if (i && !group) b->bad = 1;                           /* one number, one spelling */
            *v = b->bad ? 0 : out;
            return;
        }
    }
    b->bad = 1;
    *v = 0;
}

void bits_svarint(bitio *b, i64 *v) {
    u64 zig = ((u64)*v << 1) ^ (u64)(*v >> 63);
    bits_varint(b, &zig);
    if (!b->writing) *v = (i64)(zig >> 1) ^ -(i64)(zig & 1);
}

void bits_float(bitio *b, float *v) {
    u64 raw = 0;
    if (b->writing) {
        u32 w;
        const float f = isfinite(*v) ? *v : 0;
        memcpy(&w, &f, 4);
        raw = w;
    }
    bits_raw(b, &raw, 32);
    if (b->writing) return;
    const u32 w = (u32)raw;
    memcpy(v, &w, 4);
    if (!isfinite(*v)) { b->bad = 1; *v = 0; }
}

/* --- quantised numbers --- */

static int steps_ok(bitio *b, int n) { if (n < 1 || n > 24) { b->bad = 1; return 0; } return 1; }

static u32 quantise(float v, float lo, float hi, int n) {
    const u32 top = (1u << n) - 1;
    if (!(v > lo)) return 0;          /* also NaN */
    if (v >= hi) return top;
    return (u32)(((double)v - lo) / ((double)hi - lo) * top + 0.5);
}
static float dequantise(u32 q, float lo, float hi, int n) {
    const u32 top = (1u << n) - 1;
    return q >= top ? hi : (float)(lo + ((double)hi - lo) * q / top);
}
static u32 quantise_angle(float v, int n) {
    if (!isfinite(v)) return 0;
    const double turns = (double)v / TWO_PI;
    return (u32)(i64)floor((turns - floor(turns)) * (double)(1u << n) + 0.5) & ((1u << n) - 1);
}
static float dequantise_angle(u32 q, int n) {
    const u32 half = 1u << (n - 1);
    return (float)(((double)q - (q >= half ? 2.0 * half : 0)) * TWO_PI / (double)(1u << n));
}

float bits_snap(float v, float lo, float hi, int n) { return n < 1 || n > 24 || !(hi > lo) ? v : dequantise(quantise(v, lo, hi, n), lo, hi, n); }
float bits_snap_angle(float v, int n) { return n < 1 || n > 24 ? v : dequantise_angle(quantise_angle(v, n), n); }

void bits_quant(bitio *b, float *v, float lo, float hi, int n) {
    if (!steps_ok(b, n) || !(hi > lo)) { b->bad = 1; if (!b->writing) *v = lo; return; }
    u32 q = b->writing ? quantise(*v, lo, hi, n) : 0;
    bits_uint(b, &q, 0, (1u << n) - 1);
    if (!b->writing) *v = dequantise(q, lo, hi, n);
}

void bits_angle(bitio *b, float *v, int n) {
    if (!steps_ok(b, n)) { if (!b->writing) *v = 0; return; }
    u32 q = b->writing ? quantise_angle(*v, n) : 0;
    bits_uint(b, &q, 0, (1u << n) - 1);
    if (!b->writing) *v = dequantise_angle(q, n);
}

void bits_vec3(bitio *b, vec3 *v, float lo, float hi, int n) { bits_quant(b, &v->x, lo, hi, n); bits_quant(b, &v->y, lo, hi, n); bits_quant(b, &v->z, lo, hi, n); }

/* The direction is pushed onto an octahedron and that unfolded into a square */
void bits_dir(bitio *b, vec3 *v, int n) {
    float px = 0, py = 0;
    if (b->writing) {
        const float sum = fabsf(v->x) + fabsf(v->y) + fabsf(v->z);
        const vec3 d = sum > 1e-12f && isfinite(sum) ? v3_mul(*v, 1 / sum) : v3(0, 0, 1);
        px = d.x; py = d.y;
        if (d.z < 0) { px = (d.x >= 0 ? 1 : -1) * (1 - fabsf(d.y)); py = (d.y >= 0 ? 1 : -1) * (1 - fabsf(d.x)); }
    }
    bits_quant(b, &px, -1, 1, n);
    bits_quant(b, &py, -1, 1, n);
    if (b->writing) return;
    vec3 d = v3(px, py, 1 - fabsf(px) - fabsf(py));
    if (d.z < 0) { const float fx = d.x; d.x = (fx >= 0 ? 1 : -1) * (1 - fabsf(d.y)); d.y = (d.y >= 0 ? 1 : -1) * (1 - fabsf(fx)); }
    const float len = v3_len(d);
    *v = len > 1e-6f ? v3_mul(d, 1 / len) : v3(0, 0, 1);
}

/* --- bytes --- */

void bits_align(bitio *b) {
    const int gap = (int)(-b->at & 7);
    u64 zero = 0;
    bits_raw(b, &zero, gap);
    if (zero) b->bad = 1;
}

void bits_bytes(bitio *b, void *p, size_t n) {
    if (!room(b, (u64)n * 8)) { if (!b->writing) memset(p, 0, n); return; }
    if (!(b->at & 7)) {
        if (b->writing) memcpy(b->data + (b->at >> 3), p, n); else memcpy(p, b->data + (b->at >> 3), n);
        b->at += (u64)n * 8;
        return;
    }
    u8 *const bytes = p;
    for (size_t i = 0; i < n; i++) { if (b->writing) put(b, bytes[i], 8); else bytes[i] = (u8)get(b, 8); }
}

const u8 *bits_view(bitio *b, size_t n) {
    if (b->writing || (b->at & 7)) b->bad = 1;
    if (!room(b, (u64)n * 8)) return 0;
    const u8 *const p = b->data + (b->at >> 3);
    b->at += (u64)n * 8;
    return p;
}

void bits_blob(bitio *b, void *p, u32 *n, u32 max) {
    bits_uint(b, n, 0, max);
    if (b->bad) { if (!b->writing) *n = 0; return; }
    bits_bytes(b, p, *n);
    if (b->bad && !b->writing) *n = 0;
}

/* Length of the valid text at the start of s[0..n): well-formed UTF-8, no control characters. They would let a
 * player's name or chat line move the cursor in a server terminal or break the log. */
static size_t clean_text(const u8 *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        const u8 c = s[i];
        u32 code;
        size_t len;
        if (c < 0x80) { code = c; len = 1; }
        else if (c >= 0xc2 && c <= 0xdf) { code = c & 0x1f; len = 2; }
        else if (c >= 0xe0 && c <= 0xef) { code = c & 0x0f; len = 3; }
        else if (c >= 0xf0 && c <= 0xf4) { code = c & 0x07; len = 4; }
        else break;
        if (len > n - i) break;
        size_t k = 1;
        for (; k < len; k++) { if ((s[i + k] & 0xc0) != 0x80) break; code = code << 6 | (s[i + k] & 0x3f); }
        if (k < len) break;
        if (code < 0x20 || (code >= 0x7f && code < 0xa0)) break;                    /* C0, DEL, C1 */
        if ((len == 3 && code < 0x800) || (len == 4 && code < 0x10000) || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) break;
        if (code == 0x2028 || code == 0x2029 || (code >= 0x202a && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069)) break; /* line breaks, text direction */
        i += len;
    }
    return i;
}

void bits_string(bitio *b, char *s, size_t cap) {
    if (!cap || cap > 65536) { b->bad = 1; return; }
    u32 n = 0;
    if (b->writing) {
        const size_t len = strnlen(s, cap - 1), ok = clean_text((const u8 *)s, len);
        /* A too long text may end inside a character: that tail is cut. Anything else wrong is the caller's mistake */
        if (ok < len && !(len == cap - 1 && len - ok < 4)) { b->bad = 1; return; }
        n = (u32)ok;
    }
    bits_uint(b, &n, 0, (u32)cap - 1);
    if (b->bad) { if (!b->writing) s[0] = 0; return; }
    bits_bytes(b, s, n);
    if (b->writing) return;
    s[n] = 0;
    if (b->bad || clean_text((const u8 *)s, n) != n) { b->bad = 1; s[0] = 0; }
}

/* --- against a baseline --- */

/* 0 = same. 10 = a step that fits in `small` bits with sign. 11 = the whole value.
 * With wrap the range is a circle (angles) and the step goes the short way round. */
static void delta_steps(bitio *b, u32 *q, u32 base, int n, int wrap) {
    const u32 top = n >= 32 ? ~0u : (1u << n) - 1;
    const int small = n / 2;
    if (base > top) { b->bad = 1; base = 0; }
    u32 changed = 0, far = 0;
    i32 step = 0;
    if (b->writing) {
        if (*q > top) { b->bad = 1; return; }
        const i64 direct = (i64)*q - (i64)base, span = (i64)top + 1;
        const i64 d = !wrap ? direct : direct >= span / 2 ? direct - span : direct < -span / 2 ? direct + span : direct;
        changed = d != 0;
        far = small < 2 || d < -(1ll << (small - 1)) || d >= (1ll << (small - 1));
        step = far ? 0 : (i32)d;
    }
    bits_flag(b, &changed);
    if (!changed) { if (!b->writing) *q = base; return; }
    if (small >= 2) bits_flag(b, &far); else far = 1;
    if (far) { bits_uint(b, q, 0, top); return; }
    bits_int(b, &step, -(1 << (small - 1)), (1 << (small - 1)) - 1);
    if (b->writing) return;
    const i64 v = (i64)base + step;
    if (!step) { b->bad = 1; *q = base; }                                           /* "changed" by nothing */
    else if (wrap) *q = (u32)v & top;
    else if (v < 0 || v > (i64)top) { b->bad = 1; *q = base; }
    else *q = (u32)v;
}

void bits_delta_uint(bitio *b, u32 *v, u32 base, u32 lo, u32 hi) {
    if (hi < lo || base < lo || base > hi || (b->writing && (*v < lo || *v > hi))) { b->bad = 1; if (!b->writing) *v = lo; return; }
    const u32 span = hi - lo;
    const int n = maxi(width(span), 1);
    u32 q = b->writing ? *v - lo : 0;
    delta_steps(b, &q, base - lo, n, 0);
    if (b->writing) return;
    if (q > span) { b->bad = 1; q = 0; }
    *v = b->bad ? lo : lo + q;
}

void bits_delta_quant(bitio *b, float *v, float base, float lo, float hi, int n) {
    if (!steps_ok(b, n) || !(hi > lo)) { b->bad = 1; if (!b->writing) *v = lo; return; }
    u32 q = b->writing ? quantise(*v, lo, hi, n) : 0;
    delta_steps(b, &q, quantise(base, lo, hi, n), n, 0);
    if (!b->writing) *v = dequantise(b->bad ? 0 : q, lo, hi, n);
}

void bits_delta_angle(bitio *b, float *v, float base, int n) {
    if (!steps_ok(b, n)) { if (!b->writing) *v = 0; return; }
    u32 q = b->writing ? quantise_angle(*v, n) : 0;
    delta_steps(b, &q, quantise_angle(base, n), n, 1);
    if (!b->writing) *v = dequantise_angle(b->bad ? 0 : q, n);
}

void bits_delta_vec3(bitio *b, vec3 *v, vec3 base, float lo, float hi, int n) {
    bits_delta_quant(b, &v->x, base.x, lo, hi, n); bits_delta_quant(b, &v->y, base.y, lo, hi, n); bits_delta_quant(b, &v->z, base.z, lo, hi, n);
}
