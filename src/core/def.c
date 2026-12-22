#include "core/def.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

enum { MAX_DEF_SIZE = 64 << 20 };

typedef struct parser {
    def_file *f;
    const char *p, *end;
    char *out;        /* next free byte of the string arena */
    int line;
} parser;

__attribute__((format(printf, 3, 4)))
static int fail(def_file *f, int line, const char *fmt, ...) {
    va_list ap;
    int n = line ? snprintf(f->error, sizeof f->error, "%.120s:%d: ", f->path, line)
                 : snprintf(f->error, sizeof f->error, "%.120s: ", f->path);
    va_start(ap, fmt);
    vsnprintf(f->error + n, sizeof f->error - (size_t)n, fmt, ap);
    va_end(ap);
    return -1;
}

static int is_blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static int is_word(char c) { return (u8)c > ' ' && c != '{' && c != '}' && c != '"' && c != '#' && c != 127; }

/* Skips blanks and comments, stops at a newline */
static void skip_blanks(parser *s) {
    while (s->p < s->end && is_blank(*s->p)) s->p++;
    if (s->p < s->end && *s->p == '#')
        while (s->p < s->end && *s->p != '\n') s->p++;
}

static void skip_lines(parser *s) {
    for (;;) {
        skip_blanks(s);
        if (s->p >= s->end || *s->p != '\n') return;
        s->p++;
        s->line++;
    }
}

static int unexpected(parser *s, const char *wanted) {
    if (s->p >= s->end) return fail(s->f, s->line, "expected %s, found the end of the file", wanted);
    const u8 c = (u8)*s->p;
    if (c == '\n') return fail(s->f, s->line, "expected %s, found the end of the line", wanted);
    if (c < ' ' || c == 127) return fail(s->f, s->line, "unexpected byte 0x%02x", c);
    return fail(s->f, s->line, "expected %s, found '%c'", wanted, c);
}

/* A bare word or, with quotes allowed, a "string". Null with error set on failure */
static const char *token(parser *s, int quotes, const char *wanted) {
    char *const start = s->out;
    if (s->p < s->end && is_word(*s->p)) {
        while (s->p < s->end && is_word(*s->p)) *s->out++ = *s->p++;
    } else if (quotes && s->p < s->end && *s->p == '"') {
        for (s->p++;; s->p++) {
            if (s->p >= s->end || *s->p == '\n') { fail(s->f, s->line, "string without a closing quote"); return 0; }
            if (*s->p == '"') break;
            if (*s->p == '\\') {
                if (++s->p >= s->end || (*s->p != '"' && *s->p != '\\')) { fail(s->f, s->line, "only \\\" and \\\\ may follow a backslash"); return 0; }
            } else if (((u8)*s->p < ' ' && *s->p != '\t') || *s->p == 127) {
                fail(s->f, s->line, "unexpected byte 0x%02x in a string", (u8)*s->p);
                return 0;
            }
            *s->out++ = *s->p;
        }
        s->p++;
    } else {
        unexpected(s, wanted);
        return 0;
    }
    *s->out++ = 0;
    return start;
}

static int parse_key(parser *s, def_key *k) {
    *k = (def_key){ .line = s->line };
    if (!(k->name = token(s, 0, "a key or '}'"))) return -1;
    for (;;) {
        skip_blanks(s);
        if (s->p >= s->end || *s->p == '\n' || *s->p == '}') return 0;
        if (k->count == DEF_MAX_VALUES) return fail(s->f, s->line, "'%.40s' has more than %d values", k->name, DEF_MAX_VALUES);
        if (!(k->value[k->count] = token(s, 1, "a value"))) return -1;
        k->count++;
    }
}

int def_parse(def_file *out, const char *path, const char *text, size_t size) {
    *out = (def_file){ .path = "" };
    size_t path_size = strlen(path) + 1, opens = 0, lines = 1;
    if (size > MAX_DEF_SIZE) { out->path = "definition file"; fail(out, 0, "too large"); out->path = ""; return -1; }
    for (size_t i = 0; i < size; i++) { opens += text[i] == '{'; lines += text[i] == '\n'; }

    /* Upper bounds: a token needs at most one byte more than its text, a key starts after a newline or '{' */
    char *const strings = malloc(path_size + size * 2 + 2);
    def_block *const blocks = calloc(opens + 1, sizeof *blocks);
    def_key *const keys = calloc(opens + lines + 1, sizeof *keys);
    if (!strings || !blocks || !keys) { free(strings); free(blocks); free(keys); snprintf(out->error, sizeof out->error, "out of memory"); return -1; }
    out->memory[0] = strings; out->memory[1] = blocks; out->memory[2] = keys;
    memcpy(strings, path, path_size);
    out->path = strings;
    out->blocks = blocks;

    parser s = { .f = out, .p = text, .end = text + size, .out = strings + path_size, .line = 1 };
    if (size >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) s.p += 3;
    size_t key_count = 0;
    for (;;) {
        skip_lines(&s);
        if (s.p >= s.end) return 0;
        def_block *const b = &blocks[out->block_count];
        *b = (def_block){ .line = s.line, .keys = keys + key_count };
        if (!(b->kind = token(&s, 0, "a definition"))) break;
        skip_blanks(&s);
        if (!(b->id = token(&s, 0, "an id"))) break;
        skip_blanks(&s);
        if (s.p >= s.end || *s.p != '{') { unexpected(&s, "'{'"); break; }
        s.p++;
        for (;;) {
            skip_lines(&s);
            if (s.p >= s.end) { fail(out, b->line, "'%.60s' has no closing '}'", b->id); goto bad; }
            if (*s.p == '}') { s.p++; break; }
            if (parse_key(&s, &keys[key_count])) goto bad;
            key_count++;
            b->key_count++;
        }
        out->block_count++;
    }
bad:
    out->block_count = 0;   /* nothing half-read is visible */
    return -1;
}

int def_load(def_file *out, const char *path) {
    FILE *const f = fopen(path, "rb");
    char *text = 0;
    size_t size = 0, room = 0;
    int bad = !f, error = errno;
    while (!bad) {
        if (size == room) {
            char *const grown = room > MAX_DEF_SIZE ? 0 : realloc(text, room = room ? room * 2 : 65536);
            if (!grown) { bad = 1; error = EFBIG; break; }
            text = grown;
        }
        const size_t got = fread(text + size, 1, room - size, f);
        size += got;
        if (!got) { bad = ferror(f); error = errno; break; }
    }
    if (f) fclose(f);
    int result = -1;
    if (bad) {
        *out = (def_file){ .path = "" };
        snprintf(out->error, sizeof out->error, "%.160s: %s", path, strerror(error));
    } else {
        result = def_parse(out, path, text, size);
    }
    free(text);
    return result;
}

void def_free(def_file *f) {
    for (size_t i = 0; i < COUNT(f->memory); i++) { free(f->memory[i]); f->memory[i] = 0; }
    f->blocks = 0;
    f->block_count = 0;
    f->path = "";
}

const def_key *def_find(const def_block *b, const char *key) {
    for (int i = 0; i < b->key_count; i++)
        if (!strcmp(b->keys[i].name, key)) return &b->keys[i];
    return 0;
}

const char *def_str(const def_block *b, const char *key, const char *fallback) {
    const def_key *const k = def_find(b, key);
    return k && k->count ? k->value[0] : fallback;
}

float def_num(const def_block *b, const char *key, float fallback) {
    const char *const text = def_str(b, key, 0);
    float v;
    return text && def_num_ok(text, &v) ? v : fallback;
}

int def_num_ok(const char *text, float *out) {
    if (!*text || text[strspn(text, "0123456789+-.eE")]) return 0;   /* no hex, inf, nan or blanks */
    char *end;
    const float v = strtof(text, &end);
    if (*end || !isfinite(v)) return 0;
    *out = v;
    return 1;
}
