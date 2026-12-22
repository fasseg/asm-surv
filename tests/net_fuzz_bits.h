/* Fuzzing of the bit encoding, shared by test_net_bits (short) and fuzz_net (as long as asked).
 * A random list of fields is written, read back and compared; then the bytes are damaged and read again:
 * whatever comes out must lie inside each field's range. Reads out of bounds are the sanitizer's to catch. */
#pragma once
#include "net/bits.h"
#include <stdio.h>
#include <stdlib.h>

enum { FZ_RAW, FZ_FLAG, FZ_UINT, FZ_INT, FZ_VARINT, FZ_SVARINT, FZ_FLOAT, FZ_QUANT, FZ_ANGLE, FZ_VEC3, FZ_DIR, FZ_ALIGN, FZ_BYTES, FZ_BLOB, FZ_STRING,
       FZ_D_UINT, FZ_D_QUANT, FZ_D_ANGLE, FZ_D_VEC3, FZ_KINDS, FZ_FIELDS = 48, FZ_TEXT = 24 };
typedef struct fz_field { u8 kind; int n; u32 lo, hi, base; float flo, fhi, fbase; vec3 vbase; } fz_field;
typedef struct fz_value { u64 u; i64 i; float f; vec3 v; u32 len; u8 bytes[FZ_TEXT]; char text[FZ_TEXT]; } fz_value;

static long fz_fails;
#define FZ_CHECK(c) do { if (!(c)) { if (fz_fails++ < 20) printf("%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static float fz_float(rng *r) {
    switch (rng_below(r, 8)) {
    case 0: return 0;
    case 1: return NAN;
    case 2: return INFINITY;
    case 3: return -1e30f;
    default: return rng_range(r, -5000, 5000);
    }
}

static void fz_make(rng *r, fz_field *f, fz_value *v) {
    static const char *const words[] = { "", "a", "wolf", "Gr\xc3\xbc\xc3\x9f" "e", "\xe6\x97\xa5\xe6\x9c\xac", "\xf0\x9f\x90\xba!", "plain old text here", "exactly-23-bytes-long!!" };
    memset(f, 0, sizeof *f);
    memset(v, 0, sizeof *v);
    f->kind = (u8)rng_below(r, FZ_KINDS);
    f->n = 1 + (int)rng_below(r, 24);
    const u32 a = rng_u32(r) >> rng_below(r, 32), b = rng_u32(r) >> rng_below(r, 32);
    f->lo = a < b ? a : b; f->hi = a < b ? b : a;
    f->flo = rng_range(r, -4000, 0); f->fhi = f->flo + rng_range(r, 0.01f, 8000);
    f->base = f->lo + rng_below(r, f->hi - f->lo + 1 ? f->hi - f->lo + 1 : 1);
    f->fbase = fz_float(r); f->vbase = v3(fz_float(r), fz_float(r), fz_float(r));
    switch (f->kind) {
    case FZ_RAW: f->n = (int)rng_below(r, 65); v->u = f->n ? ((u64)rng_u32(r) << 32 | rng_u32(r)) >> (64 - f->n) : 0; break;
    case FZ_FLAG: v->u = rng_below(r, 2); break;
    case FZ_UINT: v->u = f->lo + rng_below(r, f->hi - f->lo + 1 ? f->hi - f->lo + 1 : 1); break;
    case FZ_INT: v->i = (i32)(f->lo - 0x80000000u) + (i64)rng_below(r, f->hi - f->lo + 1 ? f->hi - f->lo + 1 : 1); break;
    case FZ_VARINT: v->u = ((u64)rng_u32(r) << 32 | rng_u32(r)) >> rng_below(r, 64); break;
    case FZ_SVARINT: v->i = (i64)(((u64)rng_u32(r) << 32 | rng_u32(r)) >> rng_below(r, 64)) * (rng_below(r, 2) ? 1 : -1); break;
    case FZ_D_UINT: v->u = rng_below(r, 3) == 0 ? f->base : rng_below(r, 2) && f->base < f->hi ? f->base + 1 : f->lo + rng_below(r, f->hi - f->lo + 1 ? f->hi - f->lo + 1 : 1); break;
    case FZ_D_QUANT: case FZ_D_ANGLE: v->f = rng_below(r, 3) == 0 ? f->fbase : rng_below(r, 2) ? f->fbase + rng_range(r, -0.01f, 0.01f) : fz_float(r); break;
    case FZ_D_VEC3: v->v = rng_below(r, 3) == 0 ? f->vbase : v3(f->vbase.x + rng_range(r, -0.1f, 0.1f), fz_float(r), f->vbase.z); break;
    case FZ_BYTES: case FZ_BLOB: v->len = f->kind == FZ_BYTES ? (u32)f->n : rng_below(r, FZ_TEXT + 1); for (u32 i = 0; i < FZ_TEXT; i++) v->bytes[i] = (u8)rng_u32(r); break;
    case FZ_STRING: snprintf(v->text, sizeof v->text, "%s", words[rng_below(r, COUNT(words))]); break;
    default: v->f = fz_float(r); v->v = v3(fz_float(r), fz_float(r), fz_float(r)); break;
    }
}

static void fz_xfer(bitio *b, const fz_field *f, fz_value *v) {
    u32 u = (u32)v->u;
    i32 i = (i32)v->i;
    switch (f->kind) {
    case FZ_RAW: bits_raw(b, &v->u, f->n); break;
    case FZ_FLAG: bits_flag(b, &u); v->u = u; break;
    case FZ_UINT: bits_uint(b, &u, f->lo, f->hi); v->u = u; break;
    case FZ_INT: bits_int(b, &i, (i32)(f->lo - 0x80000000u), (i32)(f->hi - 0x80000000u)); v->i = i; break;
    case FZ_VARINT: bits_varint(b, &v->u); break;
    case FZ_SVARINT: bits_svarint(b, &v->i); break;
    case FZ_FLOAT: bits_float(b, &v->f); break;
    case FZ_QUANT: bits_quant(b, &v->f, f->flo, f->fhi, f->n); break;
    case FZ_ANGLE: bits_angle(b, &v->f, f->n); break;
    case FZ_VEC3: bits_vec3(b, &v->v, f->flo, f->fhi, f->n); break;
    case FZ_DIR: bits_dir(b, &v->v, f->n); break;
    case FZ_ALIGN: bits_align(b); break;
    case FZ_BYTES: bits_bytes(b, v->bytes, (size_t)f->n); break;
    case FZ_BLOB: bits_blob(b, v->bytes, &v->len, FZ_TEXT); break;
    case FZ_STRING: bits_string(b, v->text, FZ_TEXT); break;
    case FZ_D_UINT: bits_delta_uint(b, &u, f->base, f->lo, f->hi); v->u = u; break;
    case FZ_D_QUANT: bits_delta_quant(b, &v->f, f->fbase, f->flo, f->fhi, f->n); break;
    case FZ_D_ANGLE: bits_delta_angle(b, &v->f, f->fbase, f->n); break;
    case FZ_D_VEC3: bits_delta_vec3(b, &v->v, f->vbase, f->flo, f->fhi, f->n); break;
    }
}

static float fz_turn(float a, float b) { const double turn = 6.283185307179586, d = fmod(fabs((double)a - (double)b), turn); return (float)(d > turn / 2 ? turn - d : d); }

/* What reading gave must be what was written, as closely as the field allows */
static void fz_same(const fz_field *f, const fz_value *w, const fz_value *g) {
    const int bits = mini(f->n, 24);
    const float step = (f->fhi - f->flo) / (float)((1u << bits) - 1), slack = step * 0.501f + fabsf(f->fhi) * 1e-6f + fabsf(f->flo) * 1e-6f;
    const float turn = 2 * PI_F / (float)(1u << bits) * 0.501f + 1e-5f;
    switch (f->kind) {
    case FZ_RAW: case FZ_FLAG: case FZ_UINT: case FZ_VARINT: case FZ_D_UINT: FZ_CHECK(w->u == g->u); break;
    case FZ_INT: case FZ_SVARINT: FZ_CHECK(w->i == g->i); break;
    case FZ_FLOAT: FZ_CHECK(isfinite(w->f) ? w->f == g->f : g->f == 0); break;
    case FZ_QUANT: case FZ_D_QUANT: FZ_CHECK(isnan(w->f) ? g->f == f->flo : fabsf(clampf(w->f, f->flo, f->fhi) - g->f) <= slack); FZ_CHECK(g->f == bits_snap(w->f, f->flo, f->fhi, f->n)); break;
    case FZ_ANGLE: case FZ_D_ANGLE: FZ_CHECK(!isfinite(w->f) || fabsf(w->f) > 1e4f || fz_turn(w->f, g->f) <= turn); FZ_CHECK(g->f == bits_snap_angle(w->f, f->n)); break;
    case FZ_VEC3: case FZ_D_VEC3: FZ_CHECK(isnan(w->v.y) || fabsf(clampf(w->v.y, f->flo, f->fhi) - g->v.y) <= slack); break;
    case FZ_DIR: {
        const vec3 a = v3_norm(w->v);
        if (isfinite(w->v.x) && isfinite(w->v.y) && isfinite(w->v.z) && fabsf(w->v.x) + fabsf(w->v.y) + fabsf(w->v.z) > 1e-3f && fabsf(w->v.x) < 1e10f && fabsf(w->v.y) < 1e10f && fabsf(w->v.z) < 1e10f) FZ_CHECK(v3_dist(a, g->v) <= 6.0f / (float)(1u << bits) + 1e-4f);
        break;
    }
    case FZ_BYTES: FZ_CHECK(!memcmp(w->bytes, g->bytes, (size_t)f->n)); break;
    case FZ_BLOB: FZ_CHECK(w->len == g->len && !memcmp(w->bytes, g->bytes, w->len)); break;
    case FZ_STRING: FZ_CHECK(!strcmp(w->text, g->text)); break;
    }
}

/* What any read, good or bad, must respect */
static void fz_sane(const fz_field *f, const fz_value *g) {
    switch (f->kind) {
    case FZ_RAW: FZ_CHECK(f->n == 64 || g->u >> f->n == 0); break;
    case FZ_FLAG: FZ_CHECK(g->u <= 1); break;
    case FZ_UINT: case FZ_D_UINT: FZ_CHECK(g->u >= f->lo && g->u <= f->hi); break;
    case FZ_INT: FZ_CHECK(g->i >= (i32)(f->lo - 0x80000000u) && g->i <= (i32)(f->hi - 0x80000000u)); break;
    case FZ_FLOAT: FZ_CHECK(isfinite(g->f)); break;
    case FZ_QUANT: case FZ_D_QUANT: FZ_CHECK(g->f >= f->flo && g->f <= f->fhi); break;
    case FZ_ANGLE: case FZ_D_ANGLE: FZ_CHECK(g->f >= -PI_F - 1e-5f && g->f <= PI_F + 1e-5f); break;
    case FZ_VEC3: case FZ_D_VEC3: FZ_CHECK(g->v.x >= f->flo && g->v.x <= f->fhi && g->v.y >= f->flo && g->v.y <= f->fhi && g->v.z >= f->flo && g->v.z <= f->fhi); break;
    case FZ_DIR: FZ_CHECK(fabsf(v3_len(g->v) - 1) < 1e-3f); break;
    case FZ_BLOB: FZ_CHECK(g->len <= FZ_TEXT); break;
    case FZ_STRING: {
        const size_t n = strnlen(g->text, FZ_TEXT);
        FZ_CHECK(n < FZ_TEXT);
        for (size_t k = 0; k < n; k++) FZ_CHECK((u8)g->text[k] >= 0x20 && g->text[k] != 0x7f);
        break;
    }
    }
}

static void fuzz_bits_once(rng *r) {
    fz_field fields[FZ_FIELDS];
    fz_value wrote[FZ_FIELDS], got[FZ_FIELDS];
    u8 buf[1500 + 8], *const damaged = malloc(1500);      /* its own block, so that a byte too far is noticed */
    const int count = 1 + (int)rng_below(r, FZ_FIELDS);
    memset(buf, 0xa5, sizeof buf);
    bitio w = bits_writer(buf, 1500);
    for (int i = 0; i < count; i++) { fz_make(r, &fields[i], &wrote[i]); got[i] = wrote[i]; fz_xfer(&w, &fields[i], &got[i]); }
    FZ_CHECK(!w.bad);
    const size_t size = bits_size(&w);
    for (int i = 0; i < 8; i++) FZ_CHECK(buf[1500 + i] == 0xa5);

    bitio rd = bits_reader(buf, size);
    for (int i = 0; i < count; i++) { memset(&got[i], 0x5a, sizeof got[i]); fz_xfer(&rd, &fields[i], &got[i]); FZ_CHECK(!rd.bad); if (!rd.bad) fz_same(&fields[i], &wrote[i], &got[i]); }
    FZ_CHECK(bits_size(&rd) == size);

    /* Reading into a second writer gives the same bytes: nothing is spelled in two ways */
    u8 again[1500];
    bitio w2 = bits_writer(again, sizeof again);
    for (int i = 0; i < count; i++) { fz_value v = wrote[i]; fz_xfer(&w2, &fields[i], &v); }
    FZ_CHECK(bits_size(&w2) == size && !memcmp(again, buf, size));

    for (int round = 0; round < 6 && damaged; round++) {
        size_t n = size;
        memcpy(damaged, buf, size);
        switch (rng_below(r, 4)) {
        case 0: n = rng_below(r, (u32)size + 1); break;                                              /* cut off */
        case 1: for (int k = 1 + (int)rng_below(r, 4); k-- && size;) damaged[rng_below(r, (u32)size)] ^= (u8)(1u << rng_below(r, 8)); break;
        case 2: for (size_t k = rng_below(r, (u32)size + 1); k < size; k++) damaged[k] = (u8)rng_u32(r); break;
        default: for (size_t k = 0; k < size; k++) damaged[k] = rng_below(r, 2) ? 0xff : 0; break;
        }
        u8 *const tight = malloc(n ? n : 1);
        if (!tight) break;
        memcpy(tight, damaged, n);
        bitio d = bits_reader(tight, n);
        for (int i = 0; i < count; i++) {
            fz_value v;
            memset(&v, 0, sizeof v);
            fz_xfer(&d, &fields[i], &v);
            fz_sane(&fields[i], &v);
            FZ_CHECK(d.at <= d.end);
        }
        free(tight);
    }
    free(damaged);
}
