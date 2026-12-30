#include "ui/textedit.h"

int text_printable(u32 c) {
    static const u16 more[] = { 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2026, 0x20ac, 0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x2605 };
    if (c >= 0x20 && c < 0x7f) return 1;
    if (c > 0xa0 && c < 0x100) return c != 0xad;                   /* not the soft hyphen, it is invisible */
    for (size_t i = 0; i < COUNT(more); i++) if (more[i] == c) return 1;
    return 0;
}

u32 text_next(const char **s) {
    const u8 *p = (const u8 *)*s;
    u32 c = *p;
    if (!c) return 0;
    const int more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : -1;
    p++;
    if (more < 0) { *s = (const char *)p; return 0xfffd; }
    if (more) c &= 0x3fu >> more;
    for (int i = 0; i < more; i++) {
        if ((*p & 0xc0) != 0x80) { *s = (const char *)p; return 0xfffd; }
        c = c << 6 | (*p++ & 0x3f);
    }
    *s = (const char *)p;
    /* Too long a form, half a surrogate pair, beyond Unicode */
    if ((more == 2 && c < 0x800) || (more == 3 && (c < 0x10000 || c > 0x10ffff)) || (c >= 0xd800 && c < 0xe000)) return 0xfffd;
    return c;
}

static int is_tail(char c) { return ((u8)c & 0xc0) == 0x80; }
static int is_space(char c) { return c == ' '; }
static int before(const char *b, int at) { if (at > 0) do at--; while (at > 0 && is_tail(b[at])); return at; }
static int after(const char *b, int at) { if (b[at]) do at++; while (is_tail(b[at])); return at; }
/* A word is what stands between spaces; dots and colons end one too, for addresses */
static int kind(char c) { return is_space(c) ? 0 : strchr(".:,;/[]()-", c) && c ? 1 : 2; }
static int word_before(const char *b, int at) {
    while (at > 0 && is_space(b[at - 1])) at--;
    const int k = at > 0 ? kind(b[at - 1]) : 0;
    while (at > 0 && kind(b[at - 1]) == k && !is_space(b[at - 1])) at--;
    return at;
}
static int word_after(const char *b, int at) {
    const int k = b[at] ? kind(b[at]) : 0;
    while (b[at] && k && kind(b[at]) == k) at++;
    while (is_space(b[at])) at++;
    return at;
}

void te_fix(text_edit *e, const char *buf) {
    const int n = (int)strlen(buf);
    e->cursor = clampi(e->cursor, 0, n);
    e->anchor = clampi(e->anchor, 0, n);
    while (e->cursor > 0 && is_tail(buf[e->cursor])) e->cursor--;
    while (e->anchor > 0 && is_tail(buf[e->anchor])) e->anchor--;
}
int te_selection(const text_edit *e, int *from, int *to) {
    *from = mini(e->cursor, e->anchor); *to = maxi(e->cursor, e->anchor);
    return *to - *from;
}
static void cut(text_edit *e, char *buf, int from, int to) {
    memmove(buf + from, buf + to, strlen(buf + to) + 1);
    e->cursor = e->anchor = from;
}

int text_digits(char *out, int size, const char *text) {
    int n = 0;
    for (; *text && n < size - 1; text++) if (*text >= '0' && *text <= '9') out[n++] = *text;
    out[n] = 0;
    return n;
}

int te_insert(text_edit *e, char *buf, int size, const char *text) {
    char add[512];
    int n = 0, from, to;
    te_fix(e, buf);
    const int room = size - 1 - (int)strlen(buf) + te_selection(e, &from, &to);
    for (const char *p = text; *p;) {
        const char *at = p;
        const u32 c = text_next(&p);
        const int len = (int)(p - at);
        if (!text_printable(c)) continue;
        if (n + len > mini(room, (int)sizeof add)) break;
        memcpy(add + n, at, (size_t)len);
        n += len;
    }
    if (!n) return 0;
    if (to > from) cut(e, buf, from, to);
    memmove(buf + from + n, buf + from, strlen(buf + from) + 1);
    memcpy(buf + from, add, (size_t)n);
    e->cursor = e->anchor = from + n;
    return n;
}

int te_apply(text_edit *e, char *buf, text_op op, int select) {
    int from, to;
    te_fix(e, buf);
    const int marked = te_selection(e, &from, &to), at = e->cursor;
    switch (op) {
    case TE_LEFT: e->cursor = marked && !select ? from : before(buf, at); break;
    case TE_RIGHT: e->cursor = marked && !select ? to : after(buf, at); break;
    case TE_WORD_LEFT: e->cursor = word_before(buf, at); break;
    case TE_WORD_RIGHT: e->cursor = word_after(buf, at); break;
    case TE_HOME: e->cursor = 0; break;
    case TE_END: e->cursor = (int)strlen(buf); break;
    case TE_ALL: e->anchor = 0; e->cursor = (int)strlen(buf); return 0;
    case TE_WORD:                                          /* the word under the cursor, for a double click */
        for (from = at; from > 0 && !is_space(buf[from - 1]);) from--;
        for (to = at; buf[to] && !is_space(buf[to]);) to++;
        e->anchor = from; e->cursor = to;
        return 0;
    case TE_BACKSPACE: case TE_DELETE: case TE_WORD_BACKSPACE: case TE_WORD_DELETE:
        if (!marked) {
            from = op == TE_BACKSPACE ? before(buf, at) : op == TE_WORD_BACKSPACE ? word_before(buf, at) : at;
            to = op == TE_DELETE ? after(buf, at) : op == TE_WORD_DELETE ? word_after(buf, at) : at;
        }
        if (from == to) return 0;
        cut(e, buf, from, to);
        return 1;
    }
    if (!select) e->anchor = e->cursor;
    return 0;
}
