#include "net_fuzz_bits.h"
#include <time.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

/* How game code is meant to use it: one function per struct */
typedef struct mover { u32 id; u8 alive, kind; vec3 pos; float yaw, health; char name[16]; i32 score; u64 tick; } mover;
static void xfer_mover(bitio *b, mover *m, const mover *base) {
    BITS_UINT(b, m->id, 0, 1023); BITS_FLAG(b, m->alive); BITS_UINT(b, m->kind, 0, 5);
    bits_delta_vec3(b, &m->pos, base->pos, -2048, 2048, 20);
    bits_delta_angle(b, &m->yaw, base->yaw, 12);
    bits_quant(b, &m->health, 0, 100, 7);
    bits_string(b, m->name, sizeof m->name);
    BITS_INT(b, m->score, -1000, 1000);
    BITS_VARINT(b, m->tick);
}

static void test_struct(void) {
    const mover base = { .pos = { 10, 20, 30 }, .yaw = 1 };
    mover m = { 777, 1, 3, { 10.25f, 20, -400 }, 1.01f, 55, "Ada", -12, 123456789 }, got = { 0 };
    u8 buf[64];
    bitio w = bits_writer(buf, sizeof buf);
    xfer_mover(&w, &m, &base);
    CHECK(!w.bad);
    const size_t size = bits_size(&w);
    bitio r = bits_reader(buf, size);
    xfer_mover(&r, &got, &base);
    CHECK(!r.bad && bits_size(&r) == size);
    CHECK(got.id == 777 && got.alive == 1 && got.kind == 3 && got.score == -12 && got.tick == 123456789 && !strcmp(got.name, "Ada"));
    CHECK(fabsf(got.pos.x - 10.25f) < 0.004f && got.pos.y == bits_snap(20, -2048, 2048, 20) && fabsf(got.pos.z + 400) < 0.004f);
    CHECK(fabsf(got.yaw - 1.01f) < 0.001f && fabsf(got.health - 55) < 0.4f);
    /* An unchanged struct costs one bit per delta field */
    mover same = base, back = { 0 };
    snprintf(same.name, sizeof same.name, "%s", "");
    w = bits_writer(buf, sizeof buf);
    xfer_mover(&w, &same, &base);
    CHECK(!w.bad && w.at == 10 + 1 + 3 + 3 + 1 + 7 + 4 + 11 + 8);
    r = bits_reader(buf, bits_size(&w));
    xfer_mover(&r, &back, &base);
    CHECK(!r.bad && back.yaw == bits_snap_angle(1, 12));
    /* Cut off anywhere: flagged, nothing wild comes out */
    for (size_t n = 0; n < size; n++) {
        u8 *const part = malloc(n ? n : 1);
        memcpy(part, buf, n);
        mover cut;
        memset(&cut, 0xee, sizeof cut);
        bitio c = bits_reader(part, n);
        xfer_mover(&c, &cut, &base);
        if (n < bits_size(&w)) CHECK(c.bad);
        CHECK(cut.id <= 1023 && cut.kind <= 5 && cut.score >= -1000 && cut.score <= 1000 && strnlen(cut.name, 16) < 16);
        free(part);
    }
}

static void test_layout(void) {
    /* The wire format, byte for byte: lowest bits first */
    u8 buf[16] = { 0 };
    bitio w = bits_writer(buf, sizeof buf);
    u32 a = 5, b = 1, c = 300;
    u64 v = 300;
    bits_uint(&w, &a, 0, 7); bits_flag(&w, &b); bits_uint(&w, &c, 100, 355); bits_varint(&w, &v);
    CHECK(w.at == 3 + 1 + 8 + 16 && !w.bad);
    CHECK(buf[0] == (5 | 1 << 3 | (200 & 15) << 4) && buf[1] == (200 >> 4 | (0xac & 15) << 4) && buf[2] == (0xac >> 4 | (2 & 15) << 4) && buf[3] == 0);

    /* Ranges use as few bits as they need, a single value none */
    static const struct { u32 lo, hi; int bits; } ranges[] = { { 7, 7, 0 }, { 0, 1, 1 }, { 0, 2, 2 }, { 10, 13, 2 }, { 0, 255, 8 }, { 0, 256, 9 }, { 0, 0xffffffffu, 32 }, { 0x80000000u, 0xffffffffu, 31 } };
    for (size_t i = 0; i < COUNT(ranges); i++) {
        u32 x = ranges[i].hi;
        w = bits_writer(buf, sizeof buf);
        bits_uint(&w, &x, ranges[i].lo, ranges[i].hi);
        CHECK(w.at == (u64)ranges[i].bits && !w.bad);
    }
    /* A value outside its range is not written at all */
    u32 big = 9;
    w = bits_writer(buf, sizeof buf);
    bits_uint(&w, &big, 0, 8);
    CHECK(w.bad && w.at == 0);
    /* ...and one read from the wire is refused: 3 bits hold up to 7, the range ends at 5 */
    buf[0] = 6;
    bitio r = bits_reader(buf, 1);
    u32 got = 99;
    bits_uint(&r, &got, 0, 5);
    CHECK(r.bad && got == 0);
    /* After the first error nothing moves any more */
    const u64 at = r.at;
    bits_uint(&r, &got, 3, 5);
    CHECK(r.at == at && got == 3);

    /* Varints: largest value, too long, spelled twice */
    u64 max = ~0ull, back = 0;
    w = bits_writer(buf, sizeof buf);
    bits_varint(&w, &max);
    CHECK(w.at == 80);
    r = bits_reader(buf, 10);
    bits_varint(&r, &back);
    CHECK(!r.bad && back == max);
    buf[9] = 2;
    r = bits_reader(buf, 10); bits_varint(&r, &back); CHECK(r.bad && back == 0);
    memset(buf, 0xff, sizeof buf);
    r = bits_reader(buf, sizeof buf); bits_varint(&r, &back); CHECK(r.bad && r.at <= 80);
    buf[0] = 0x80; buf[1] = 0;
    r = bits_reader(buf, 2); bits_varint(&r, &back); CHECK(r.bad);
    i64 neg = INT64_MIN, nback = 0;
    w = bits_writer(buf, sizeof buf); bits_svarint(&w, &neg);
    r = bits_reader(buf, bits_size(&w)); bits_svarint(&r, &nback); CHECK(!r.bad && nback == INT64_MIN);
    neg = -1; w = bits_writer(buf, sizeof buf); bits_svarint(&w, &neg); CHECK(w.at == 8 && buf[0] == 1);

    /* An empty or absent buffer */
    r = bits_reader(0, 0);
    bits_uint(&r, &got, 4, 9); CHECK(r.bad && got == 4);
    r = bits_reader(0, 0);
    bits_uint(&r, &got, 4, 4); CHECK(!r.bad && got == 4);
}

static void test_numbers(void) {
    u8 buf[32];
    /* Both ends are exact, so "full" stays full */
    for (int n = 1; n <= 24; n++) {
        float lo = -3.5f, hi = 100, mid = 37.2f, a = 0, b = 0, c = 0;
        bitio w = bits_writer(buf, sizeof buf);
        bits_quant(&w, &lo, -3.5f, 100, n); bits_quant(&w, &hi, -3.5f, 100, n); bits_quant(&w, &mid, -3.5f, 100, n);
        bitio r = bits_reader(buf, bits_size(&w));
        bits_quant(&r, &a, -3.5f, 100, n); bits_quant(&r, &b, -3.5f, 100, n); bits_quant(&r, &c, -3.5f, 100, n);
        CHECK(!r.bad && a == -3.5f && b == 100 && fabsf(c - 37.2f) <= 103.5f / (float)((1u << n) - 1) * 0.5001f);
        /* What comes out goes in again unchanged: no drift over many hops */
        float again = c, d = 0;
        w = bits_writer(buf, sizeof buf); bits_quant(&w, &again, -3.5f, 100, n);
        r = bits_reader(buf, bits_size(&w)); bits_quant(&r, &d, -3.5f, 100, n);
        CHECK(d == c);
    }
    /* Angles wrap instead of clamping */
    for (float a = -20; a < 20; a += 0.37f) {
        float in = a, out = 0;
        bitio w = bits_writer(buf, sizeof buf); bits_angle(&w, &in, 16);
        bitio r = bits_reader(buf, bits_size(&w)); bits_angle(&r, &out, 16);
        CHECK(!r.bad && out >= -PI_F && out < PI_F && fabsf(sinf(out) - sinf(a)) < 2e-4f && fabsf(cosf(out) - cosf(a)) < 2e-4f);
    }
    /* A small turn across the seam is a short delta */
    float yaw = -3.14f, got = 0;
    bitio w = bits_writer(buf, sizeof buf); bits_delta_angle(&w, &yaw, 3.14f, 16);
    CHECK(w.at == 2 + 8);
    bitio r = bits_reader(buf, bits_size(&w)); bits_delta_angle(&r, &got, 3.14f, 16);
    CHECK(!r.bad && fabsf(got + 3.14f) < 1e-4f);
    /* Directions */
    rng g = rng_seed(5);
    float worst = 0;
    for (int i = 0; i < 2000; i++) {
        vec3 d = v3_norm(v3(rng_range(&g, -1, 1), rng_range(&g, -1, 1), rng_range(&g, -1, 1))), out = { 0 };
        if (i < 6) d = v3(i == 0, i == 1, i == 2), d = v3_sub(d, v3(i == 3, i == 4, i == 5));
        w = bits_writer(buf, sizeof buf); bits_dir(&w, &d, 12);
        CHECK(w.at == 24);
        r = bits_reader(buf, 3); bits_dir(&r, &out, 12);
        worst = maxf(worst, v3_dist(d, out));
    }
    CHECK(worst < 0.002f);
    /* No number that is not one */
    const u32 words[] = { 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u };
    for (size_t i = 0; i < COUNT(words); i++) {
        float f = 1;
        r = bits_reader(&words[i], 4); bits_float(&r, &f);
        CHECK(r.bad && f == 0);
    }
}

static void test_text(void) {
    static const struct { const char *bytes; size_t n; int ok; } cases[] = {
        { "hello", 5, 1 }, { "", 0, 1 }, { "Gr\xc3\xbc\xc3\x9f" "e", 7, 1 }, { "\xf0\x9f\x90\xba", 4, 1 },
        { "a\nb", 3, 0 }, { "a\x1b[2J", 5, 0 }, { "tab\there", 8, 0 }, { "nul\0x", 5, 0 }, { "\x7f", 1, 0 }, { "\xc2\x85", 2, 0 },
        { "\xc3", 1, 0 }, { "\x80", 1, 0 }, { "\xc0\xaf", 2, 0 }, { "\xe0\x80\xaf", 3, 0 }, { "\xed\xa0\x80", 3, 0 }, { "\xf4\x90\x80\x80", 4, 0 }, { "\xf8\x88\x80\x80\x80", 5, 0 },
        { "\xe2\x80\xae" "evil", 7, 0 }, { "\xe2\x80\xa8", 3, 0 },
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        /* As an attacker would send it: the length and the raw bytes */
        u8 buf[40];
        char out[32];
        bitio w = bits_writer(buf, sizeof buf);
        u32 n = (u32)cases[i].n;
        bits_uint(&w, &n, 0, sizeof out - 1); bits_bytes(&w, (void *)cases[i].bytes, cases[i].n);
        memset(out, 'x', sizeof out);
        bitio r = bits_reader(buf, bits_size(&w));
        bits_string(&r, out, sizeof out);
        CHECK((!r.bad) == cases[i].ok);
        CHECK(cases[i].ok ? !memcmp(out, cases[i].bytes, cases[i].n) && out[cases[i].n] == 0 : out[0] == 0);
        /* Our own side refuses to send it, too */
        if (!memchr(cases[i].bytes, 0, cases[i].n)) {
            char in[32];
            memcpy(in, cases[i].bytes, cases[i].n); in[cases[i].n] = 0;
            w = bits_writer(buf, sizeof buf);
            bits_string(&w, in, sizeof in);
            CHECK((!w.bad) == cases[i].ok);
        }
    }
    /* Too long: cut between characters, never inside one */
    u8 buf[40];
    char out[8], in[] = "abcde\xc3\xbc\xc3\xbc";
    bitio w = bits_writer(buf, sizeof buf);
    bits_string(&w, in, sizeof out);
    bitio r = bits_reader(buf, bits_size(&w));
    bits_string(&r, out, sizeof out);
    CHECK(!w.bad && !r.bad && !strcmp(out, "abcde\xc3\xbc"));
    char in2[] = "abcdef\xc3\xbc";
    w = bits_writer(buf, sizeof buf); bits_string(&w, in2, sizeof out);
    r = bits_reader(buf, bits_size(&w)); bits_string(&r, out, sizeof out);
    CHECK(!w.bad && !r.bad && !strcmp(out, "abcdef"));
    /* A length that claims more than there is */
    u8 liar[2] = { 31, 'a' };
    r = bits_reader(liar, 2); bits_string(&r, out, 32 > sizeof out ? sizeof out : 32);
    CHECK(r.bad && out[0] == 0);
    u8 blob[8]; u32 len = 77;
    r = bits_reader(liar, 2); bits_blob(&r, blob, &len, 8);
    CHECK(r.bad && len == 0);
}

int main(void) {
    test_layout();
    test_struct();
    test_numbers();
    test_text();
    const clock_t start = clock();
    rng r = rng_seed(20261222);
    int rounds = 0;
    for (; rounds < 30000; rounds++) fuzz_bits_once(&r);
    g_fails += fz_fails != 0;
    printf("test_net_bits: %d fuzz rounds in %.2f s, %s\n", rounds, (double)(clock() - start) / CLOCKS_PER_SEC, g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
