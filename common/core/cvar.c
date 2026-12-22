#include "core/cvar.h"
#include <linux/input-event-codes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

enum { MAX_VARS = 1024, MAX_CMDS = 256, MAX_ALIASES = 128, MAX_KEYS = 768, MAX_ARGS = 64, LINE_MAX_BYTES = 1024,
       HISTORY = 64, SCROLLBACK = 1000, ROW_BYTES = 256, MAX_DEPTH = 16, MAX_COMMANDS_PER_CALL = 20000, MAX_MATCHES = 1024, MATCH_BYTES = 64 };

typedef struct command { const char *name, *usage, *help; u32 flags; cmd_fn fn; cmd_complete_fn complete; } command;
typedef struct alias { char name[32]; char *text; } alias;

static const cvar *g_vars[MAX_VARS]; static int g_var_count;
static command g_cmds[MAX_CMDS]; static int g_cmd_count;
static alias g_aliases[MAX_ALIASES]; static int g_alias_count;
static char *g_binds[MAX_KEYS];
static int g_cheats;
static cmd_fn g_elsewhere;

/* Execution state. An abort unwinds every nested alias and file. */
static int g_depth, g_budget, g_abort, g_failed;

/* Log lines may arrive from worker threads */
static pthread_mutex_t g_rows_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_rows[SCROLLBACK][ROW_BYTES];
static u32 g_row_total;               /* rows ever written, the ring index is this modulo SCROLLBACK */
static char g_filter[64];
static int g_scroll, g_page = 20;

static char g_input[LINE_MAX_BYTES]; static int g_len, g_cursor;
static char g_history[HISTORY][LINE_MAX_BYTES]; static int g_history_count, g_history_at;
static char g_stash[LINE_MAX_BYTES];  /* the line being typed while browsing the history */

static char g_match[MAX_MATCHES][MATCH_BYTES];
static struct { int active, start, index, count; char prefix[MATCH_BYTES]; } g_cycle;

/* --- text helpers --- */

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static int same_text(const char *a, const char *b) {
    while (*a && lower(*a) == lower(*b)) a++, b++;
    return lower(*a) == lower(*b);
}
static int starts_with(const char *s, const char *prefix) {
    while (*prefix) if (lower(*s++) != lower(*prefix++)) return 0;
    return 1;
}
static int contains(const char *s, const char *part) {
    if (!*part) return 1;
    for (; *s; s++) if (starts_with(s, part)) return 1;
    return 0;
}
static int is_tail(char c) { return ((u8)c & 0xc0) == 0x80; }

/* Length of the valid UTF-8 sequence at s, 0 if broken */
static int utf8_len(const char *s) {
    const u8 a = (u8)s[0];
    const int n = a < 0x80 ? 1 : a >= 0xc2 && a < 0xe0 ? 2 : a >= 0xe0 && a < 0xf0 ? 3 : a >= 0xf0 && a < 0xf5 ? 4 : 0;
    for (int i = 1; i < n; i++) if (!is_tail(s[i])) return 0;
    if ((a == 0xe0 && (u8)s[1] < 0xa0) || (a == 0xed && (u8)s[1] > 0x9f) || (a == 0xf0 && (u8)s[1] < 0x90) || (a == 0xf4 && (u8)s[1] > 0x8f)) return 0;
    return n;
}

/* Copies at most size-1 bytes without cutting a character in half */
static void copy_text(char *dst, size_t size, const char *src) {
    size_t n = strnlen(src, size);
    if (n >= size) { n = size - 1; while (n && is_tail(src[n])) n--; }
    memmove(dst, src, n);
    dst[n] = 0;
}

/* Shortest text that reads back as the same float */
static const char *number_text(float v, char out[32]) {
    for (int digits = 6; digits <= 9; digits++) {
        snprintf(out, 32, "%.*g", digits, (double)v);
        if (strtof(out, 0) == v) break;
    }
    return out;
}
static int parse_number(const char *s, float *out) {
    static const char *const on[] = { "on", "true", "yes" }, *const off[] = { "off", "false", "no" };
    for (size_t i = 0; i < COUNT(on); i++) {
        if (same_text(s, on[i])) { *out = 1; return 1; }
        if (same_text(s, off[i])) { *out = 0; return 1; }
    }
    char *end;
    *out = strtof(s, &end);
    return end != s && !*end && isfinite(*out);
}

/* --- scrollback --- */

static void add_row(const char *text, size_t n) {
    char *row = g_rows[g_row_total++ % SCROLLBACK];
    memcpy(row, text, n);
    row[n] = 0;
    if (g_scroll && contains(row, g_filter)) g_scroll++; /* keeps the view still while scrolled up */
}

static void add_text(const char *s) {
    pthread_mutex_lock(&g_rows_lock);
    do {
        size_t n = strcspn(s, "\n");
        const size_t whole = n;
        if (n >= ROW_BYTES) { n = ROW_BYTES - 1; while (n > ROW_BYTES - 5 && is_tail(s[n])) n--; }
        add_row(s, n);
        s += n;
        if (n == whole && *s) s++;
    } while (*s);
    pthread_mutex_unlock(&g_rows_lock);
}

void console_print(const char *fmt, ...) {
    char text[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    add_text(text);
}

static void __attribute__((format(printf, 1, 2))) fail(const char *fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    add_text(text);
    g_failed = 1;
}

int console_lines(const char **out, int max) {
    if (max <= 0) return 0;
    pthread_mutex_lock(&g_rows_lock);
    const u32 kept = g_row_total < SCROLLBACK ? g_row_total : SCROLLBACK;
    int matching = 0;
    for (u32 i = 0; i < kept; i++) matching += contains(g_rows[(g_row_total - kept + i) % SCROLLBACK], g_filter);
    g_page = max;
    g_scroll = clampi(g_scroll, 0, maxi(matching - max, 0));
    const int last = matching - g_scroll, first = maxi(last - max, 0);
    int seen = 0, n = 0;
    for (u32 i = 0; i < kept && seen < last; i++) {
        const char *row = g_rows[(g_row_total - kept + i) % SCROLLBACK];
        if (!contains(row, g_filter)) continue;
        if (seen++ >= first) out[n++] = row;
    }
    pthread_mutex_unlock(&g_rows_lock);
    return n;
}

/* --- variables --- */

const cvar *cvar_find(const char *name) {
    for (int i = 0; i < g_var_count; i++) if (same_text(g_vars[i]->name, name)) return g_vars[i];
    return 0;
}

static float cvar_fit(const cvar *v, float value) {
    if (v->flags & CVAR_BOOL) return value != 0;
    if (v->flags & CVAR_INT) value = roundf(value);
    return v->lo < v->hi ? clampf(value, v->lo, v->hi) : value; /* lo >= hi means unlimited */
}

static void cvar_store(const cvar *v, float value) {
    value = cvar_fit(v, value);
    if (value == *v->value) return;
    *v->value = value;
    if (v->changed) v->changed();
}

void cvar_register(const cvar *v, int count) {
    for (int i = 0; i < count; i++) {
        if (cvar_find(v[i].name)) { log_msg("cvar %s registered twice", v[i].name); continue; }
        if (g_var_count == MAX_VARS) { log_msg("too many cvars, %s ignored", v[i].name); return; }
        g_vars[g_var_count++] = &v[i];
        *v[i].value = v[i].fallback;
    }
}

int cvar_set(const char *name, float value) {
    const cvar *v = cvar_find(name);
    if (!v || !isfinite(value)) return -1;
    cvar_store(v, value);
    return 0;
}

void console_cheats_elsewhere(cmd_fn fn) { g_elsewhere = fn; }
void console_cheats(int on) {
    g_cheats = on;
    if (on) return;
    for (int i = 0; i < g_var_count; i++) if (g_vars[i]->flags & CVAR_CHEAT) cvar_store(g_vars[i], g_vars[i]->fallback);
}

static void print_cvar(const cvar *v) {
    char now[32], def[32], lo[32], hi[32];
    number_text(*v->value, now);
    number_text(v->fallback, def);
    if (v->lo < v->hi && !(v->flags & CVAR_BOOL))
        console_print("%s = %s  (default %s, %s to %s)  %s", v->name, now, def, number_text(v->lo, lo), number_text(v->hi, hi), v->help ? v->help : "");
    else console_print("%s = %s  (default %s)  %s", v->name, now, def, v->help ? v->help : "");
}

/* Rules that apply to typed input only: the game itself may always call cvar_set */
static int cvar_locked(const cvar *v) {
    if (v->flags & CVAR_READONLY) { fail("%s is read-only", v->name); return 1; }
    if (v->flags & CVAR_CHEAT && (!g_cheats || g_elsewhere)) { fail(g_elsewhere ? "%s is not for a world that is not yours alone" : "%s needs cheats", v->name); return 1; }
    return 0;
}

static void set_from_text(const cvar *v, const char *text) {
    float value;
    if (cvar_locked(v)) return;
    if (!parse_number(text, &value)) { fail("%s: '%s' is not a number", v->name, text); return; }
    cvar_store(v, value);
}

static const cvar *need_cvar(const char *name) {
    const cvar *v = cvar_find(name);
    if (!v) fail("no variable called '%s'", name);
    return v;
}

/* --- commands --- */

static command *cmd_find(const char *name) {
    for (int i = 0; i < g_cmd_count; i++) if (same_text(g_cmds[i].name, name)) return &g_cmds[i];
    return 0;
}
static alias *alias_find(const char *name) {
    for (int i = 0; i < g_alias_count; i++) if (same_text(g_aliases[i].name, name)) return &g_aliases[i];
    return 0;
}

void cmd_register(const char *name, const char *usage, const char *help, u32 flags, cmd_fn fn, cmd_complete_fn complete) {
    command *c = cmd_find(name);
    if (!c) {
        if (g_cmd_count == MAX_CMDS) { log_msg("too many commands, %s ignored", name); return; }
        c = &g_cmds[g_cmd_count++];
    }
    *c = (command){ name, usage ? usage : "", help ? help : "", flags, fn, complete };
}

/* Appends text in quotes so that the tokenizer gives back the same text */
static void quote(char *out, size_t size, const char *text) {
    size_t n = strlen(out);
    const char *const end = text + strlen(text);
    if (n + 3 > size) return;
    out[n++] = '"';
    for (; text < end && n + 4 < size; text++) {
        if (*text == '"' || *text == '\\') out[n++] = '\\';
        out[n++] = *text;
    }
    out[n++] = '"';
    out[n] = 0;
}

static void run(int argc, const char **argv) {
    if (--g_budget < 0) { fail("too many commands, stopped"); g_abort = 1; return; }
    const command *c = cmd_find(argv[0]);
    if (c) {
        if (c->flags & CVAR_CHEAT && g_elsewhere) g_elsewhere(argc, argv);
        else if (c->flags & CVAR_CHEAT && !g_cheats) fail("%s needs cheats", c->name);
        else c->fn(argc, argv);
        return;
    }
    const cvar *v = cvar_find(argv[0]);
    if (v) {
        if (argc == 1) print_cvar(v);
        else if (argc == 2) set_from_text(v, argv[1]);
        else fail("usage: %s [value]", v->name);
        return;
    }
    const alias *a = alias_find(argv[0]);
    if (a) {
        /* Copied because the alias may redefine itself. Arguments go to its last command. */
        char line[LINE_MAX_BYTES * 2];
        copy_text(line, sizeof line, a->text);
        for (int i = 1; i < argc; i++) {
            const size_t n = strlen(line);
            if (n + 2 < sizeof line) { line[n] = ' '; line[n + 1] = 0; }
            quote(line, sizeof line, argv[i]);
        }
        console_exec(line);
        return;
    }
    fail("unknown command '%s'", argv[0]);
}

int console_exec(const char *line) {
    if (g_depth == 0) { g_abort = g_failed = 0; g_budget = MAX_COMMANDS_PER_CALL; }
    if (g_abort) return -1;
    if (g_depth >= MAX_DEPTH) { fail("nested too deeply, stopped"); g_abort = 1; return -1; }
    const size_t size = strlen(line) + 1;
    /* Every token ends in a separator or the end, so the text plus terminators fits */
    char *const text = malloc(size * 2);
    if (!text) return -1;
    const int failed_before = g_failed;
    g_failed = 0;
    g_depth++;
    const char *argv[MAX_ARGS + 1], *p = line;
    while (*p && !g_abort) {
        int argc = 0, too_many = 0, open = 0;
        char *w = text;
        while (*p && *p != ';' && *p != '\n') {
            if (*p == ' ' || *p == '\t' || *p == '\r') { p++; continue; }
            if (argc == 0 && (*p == '#' || (p[0] == '/' && p[1] == '/'))) { p += strcspn(p, "\n"); break; }
            if (argc < MAX_ARGS) argv[argc++] = w; else too_many = 1;
            for (; *p && (open || !strchr(" \t\r\n;", *p)); p++) {
                if (*p == '"') open = !open;
                else if (open && *p == '\\' && (p[1] == '"' || p[1] == '\\')) *w++ = *++p;
                else *w++ = *p;
            }
            *w++ = 0;
        }
        if (*p) p++;
        if (open) { fail("missing closing quote"); break; }
        if (too_many) { fail("too many arguments"); continue; }
        argv[argc] = 0;
        if (argc && argv[0][0]) run(argc, argv);
    }
    g_depth--;
    free(text);
    const int failed = g_failed || g_abort;
    g_failed |= failed_before;
    return failed ? -1 : 0;
}

int console_exec_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fail("can't open %s", path); return -1; }
    /* One line at a time, so that a broken quote spoils one line only */
    char *line = 0;
    size_t room = 0;
    int result = 0;
    const int outer = g_depth == 0;
    if (outer) { g_abort = g_failed = 0; g_budget = MAX_COMMANDS_PER_CALL; }
    if (g_depth >= MAX_DEPTH) { fail("nested too deeply, stopped"); g_abort = 1; }
    g_depth++;
    while (!g_abort && getline(&line, &room, f) >= 0) if (console_exec(line)) result = -1;
    g_depth--;
    free(line);
    fclose(f);
    return g_abort ? -1 : result;
}

static void history_add(const char *line) {
    if (!*line || (g_history_count && !strcmp(g_history[g_history_count - 1], line))) return;
    if (g_history_count == HISTORY) memmove(g_history[0], g_history[1], sizeof g_history - sizeof g_history[0]);
    else g_history_count++;
    copy_text(g_history[g_history_count - 1], LINE_MAX_BYTES, line);
}

/* --- keys --- */

static const struct { const char *name; u16 code; } g_keys[] = {
    { "f1", KEY_F1 }, { "f2", KEY_F2 }, { "f3", KEY_F3 }, { "f4", KEY_F4 }, { "f5", KEY_F5 }, { "f6", KEY_F6 }, { "f7", KEY_F7 }, { "f8", KEY_F8 },
    { "f9", KEY_F9 }, { "f10", KEY_F10 }, { "f11", KEY_F11 }, { "f12", KEY_F12 },
    { "a", KEY_A }, { "b", KEY_B }, { "c", KEY_C }, { "d", KEY_D }, { "e", KEY_E }, { "f", KEY_F }, { "g", KEY_G }, { "h", KEY_H }, { "i", KEY_I },
    { "j", KEY_J }, { "k", KEY_K }, { "l", KEY_L }, { "m", KEY_M }, { "n", KEY_N }, { "o", KEY_O }, { "p", KEY_P }, { "q", KEY_Q }, { "r", KEY_R },
    { "s", KEY_S }, { "t", KEY_T }, { "u", KEY_U }, { "v", KEY_V }, { "w", KEY_W }, { "x", KEY_X }, { "y", KEY_Y }, { "z", KEY_Z },
    /* Bare digits are key codes, so the digit keys need another name */
    { "digit1", KEY_1 }, { "digit2", KEY_2 }, { "digit3", KEY_3 }, { "digit4", KEY_4 }, { "digit5", KEY_5 }, { "digit6", KEY_6 }, { "digit7", KEY_7 },
    { "digit8", KEY_8 }, { "digit9", KEY_9 }, { "digit0", KEY_0 },
    { "kp0", KEY_KP0 }, { "kp1", KEY_KP1 }, { "kp2", KEY_KP2 }, { "kp3", KEY_KP3 }, { "kp4", KEY_KP4 }, { "kp5", KEY_KP5 }, { "kp6", KEY_KP6 },
    { "kp7", KEY_KP7 }, { "kp8", KEY_KP8 }, { "kp9", KEY_KP9 }, { "kpplus", KEY_KPPLUS }, { "kpminus", KEY_KPMINUS }, { "kpenter", KEY_KPENTER },
    { "space", KEY_SPACE }, { "tab", KEY_TAB }, { "enter", KEY_ENTER }, { "backspace", KEY_BACKSPACE }, { "escape", KEY_ESC }, { "grave", KEY_GRAVE },
    { "minus", KEY_MINUS }, { "equal", KEY_EQUAL }, { "comma", KEY_COMMA }, { "dot", KEY_DOT }, { "slash", KEY_SLASH }, { "capslock", KEY_CAPSLOCK },
    { "shift", KEY_LEFTSHIFT }, { "ctrl", KEY_LEFTCTRL }, { "alt", KEY_LEFTALT }, { "rshift", KEY_RIGHTSHIFT }, { "rctrl", KEY_RIGHTCTRL }, { "ralt", KEY_RIGHTALT },
    { "up", KEY_UP }, { "down", KEY_DOWN }, { "left", KEY_LEFT }, { "right", KEY_RIGHT }, { "home", KEY_HOME }, { "end", KEY_END },
    { "pageup", KEY_PAGEUP }, { "pagedown", KEY_PAGEDOWN }, { "insert", KEY_INSERT }, { "delete", KEY_DELETE }, { "pause", KEY_PAUSE }, { "print", KEY_SYSRQ },
    { "mouse1", BTN_LEFT }, { "mouse2", BTN_RIGHT }, { "mouse3", BTN_MIDDLE }, { "mouse4", BTN_SIDE }, { "mouse5", BTN_EXTRA },
};

static int key_code(const char *text) {
    char *end;
    const long n = strtol(text, &end, 10);
    if (end != text && !*end) return n > 0 && n < MAX_KEYS ? (int)n : -1;
    for (size_t i = 0; i < COUNT(g_keys); i++) if (same_text(g_keys[i].name, text)) return g_keys[i].code;
    return -1;
}
static const char *key_name(int code, char out[16]) {
    for (size_t i = 0; i < COUNT(g_keys); i++) if (g_keys[i].code == code) return g_keys[i].name;
    snprintf(out, 16, "%d", code);
    return out;
}

const char *console_bound(int evdev_key) { return evdev_key > 0 && evdev_key < MAX_KEYS ? g_binds[evdev_key] : 0; }

/* --- built-in commands --- */

static void usage(const char *name) {
    const command *c = cmd_find(name);
    fail("usage: %s %s", name, c ? c->usage : "");
}
static void c_set(int argc, const char **argv) {
    if (argc != 3) { usage("set"); return; }
    const cvar *v = need_cvar(argv[1]);
    if (v) set_from_text(v, argv[2]);
}
static void c_get(int argc, const char **argv) {
    if (argc != 2) { usage("get"); return; }
    const cvar *v = need_cvar(argv[1]);
    if (v) print_cvar(v);
}
static void c_toggle(int argc, const char **argv) {
    if (argc != 2) { usage("toggle"); return; }
    const cvar *v = need_cvar(argv[1]);
    if (v && !cvar_locked(v)) cvar_store(v, *v->value == 0);
}
static void c_reset(int argc, const char **argv) {
    if (argc != 2) { usage("reset"); return; }
    if (same_text(argv[1], "all")) {
        for (int i = 0; i < g_var_count; i++) if (!(g_vars[i]->flags & CVAR_READONLY)) cvar_store(g_vars[i], g_vars[i]->fallback);
        return;
    }
    const cvar *v = need_cvar(argv[1]);
    if (v && !cvar_locked(v)) cvar_store(v, v->fallback);
}
static void c_find(int argc, const char **argv) {
    if (argc != 2) { usage("find"); return; }
    int n = 0;
    for (int i = 0; i < g_cmd_count; i++) if (contains(g_cmds[i].name, argv[1]) || contains(g_cmds[i].help, argv[1]))
        console_print("%s %s  %s", g_cmds[i].name, g_cmds[i].usage, g_cmds[i].help), n++;
    for (int i = 0; i < g_var_count; i++) if (contains(g_vars[i]->name, argv[1]) || (g_vars[i]->help && contains(g_vars[i]->help, argv[1])))
        print_cvar(g_vars[i]), n++;
    if (!n) console_print("nothing matches '%s'", argv[1]);
}
static void c_help(int argc, const char **argv) {
    if (argc == 1) {
        for (int i = 0; i < g_cmd_count; i++) console_print("%s %s  %s", g_cmds[i].name, g_cmds[i].usage, g_cmds[i].help);
        console_print("%d variables: 'find TEXT' searches them, Tab completes", g_var_count);
        return;
    }
    const command *c = cmd_find(argv[1]);
    const cvar *v = cvar_find(argv[1]);
    const alias *a = alias_find(argv[1]);
    if (c) console_print("%s %s  %s%s", c->name, c->usage, c->help, c->flags & CVAR_CHEAT ? " (cheat)" : "");
    else if (v) print_cvar(v);
    else if (a) console_print("%s is an alias: %s", a->name, a->text);
    else fail("no help for '%s'", argv[1]);
}
static void c_exec(int argc, const char **argv) {
    if (argc != 2) { usage("exec"); return; }
    if (console_exec_file(argv[1])) g_failed = 1;
}
static void c_clear(int argc, const char **argv) {
    (void)argc; (void)argv;
    pthread_mutex_lock(&g_rows_lock);
    g_row_total = 0;
    g_scroll = 0;
    pthread_mutex_unlock(&g_rows_lock);
}
static void join(char *out, size_t size, int argc, const char **argv, int first) {
    size_t n = 0;
    out[0] = 0;
    for (int i = first; i < argc && n + 1 < size; i++) {
        if (i > first) out[n++] = ' ';
        copy_text(out + n, size - n, argv[i]);
        n += strlen(out + n);
    }
}
static void c_echo(int argc, const char **argv) {
    char text[LINE_MAX_BYTES];
    join(text, sizeof text, argc, argv, 1);
    console_print("%s", text);
}
static void c_filter(int argc, const char **argv) {
    char text[sizeof g_filter];
    join(text, sizeof text, argc, argv, 1);
    pthread_mutex_lock(&g_rows_lock);
    memcpy(g_filter, text, sizeof text);
    g_scroll = 0;
    pthread_mutex_unlock(&g_rows_lock);
}
static void c_alias(int argc, const char **argv) {
    if (argc == 1) { for (int i = 0; i < g_alias_count; i++) console_print("%s: %s", g_aliases[i].name, g_aliases[i].text); return; }
    alias *a = alias_find(argv[1]);
    if (argc == 2) { if (a) console_print("%s: %s", a->name, a->text); else fail("no alias called '%s'", argv[1]); return; }
    if (cmd_find(argv[1]) || cvar_find(argv[1])) { fail("%s already exists", argv[1]); return; }
    if (strlen(argv[1]) >= sizeof a->name || strpbrk(argv[1], " \t;\"#")) { fail("bad alias name"); return; }
    char text[LINE_MAX_BYTES];
    join(text, sizeof text, argc, argv, 2);
    if (!text[0]) { /* an empty text removes it */
        if (a) { free(a->text); *a = g_aliases[--g_alias_count]; }
        return;
    }
    if (!a) {
        if (g_alias_count == MAX_ALIASES) { fail("too many aliases"); return; }
        a = &g_aliases[g_alias_count++];
        *a = (alias){ 0 };
        copy_text(a->name, sizeof a->name, argv[1]);
    }
    free(a->text);
    a->text = strdup(text);
}
static void c_bind(int argc, const char **argv) {
    char name[16];
    if (argc == 1) { for (int k = 1; k < MAX_KEYS; k++) if (g_binds[k]) console_print("%s: %s", key_name(k, name), g_binds[k]); return; }
    const int key = key_code(argv[1]);
    if (key < 0) { fail("unknown key '%s'", argv[1]); return; }
    if (argc == 2) { console_print("%s: %s", key_name(key, name), g_binds[key] ? g_binds[key] : "not bound"); return; }
    char text[LINE_MAX_BYTES];
    join(text, sizeof text, argc, argv, 2);
    free(g_binds[key]);
    g_binds[key] = text[0] ? strdup(text) : 0;
}
static void c_history(int argc, const char **argv) {
    if (argc == 1) { for (int i = 0; i < g_history_count; i++) console_print("%s", g_history[i]); return; }
    char text[LINE_MAX_BYTES];
    join(text, sizeof text, argc, argv, 1);
    history_add(text);
    g_history_at = g_history_count;
}

static int complete_vars(int index, const char **out) {
    if (index >= g_var_count) return 0;
    *out = g_vars[index]->name;
    return 1;
}
static int complete_names(int index, const char **out) {
    if (index < g_cmd_count) *out = g_cmds[index].name;
    else if (index - g_cmd_count < g_var_count) *out = g_vars[index - g_cmd_count]->name;
    else if (index - g_cmd_count - g_var_count < g_alias_count) *out = g_aliases[index - g_cmd_count - g_var_count].name;
    else return 0;
    return 1;
}
static int complete_aliases(int index, const char **out) {
    if (index >= g_alias_count) return 0;
    *out = g_aliases[index].name;
    return 1;
}
static int complete_keys(int index, const char **out) {
    if (index >= (int)COUNT(g_keys)) return 0;
    *out = g_keys[index].name;
    return 1;
}

static const command g_builtin[] = {
    { "set", "NAME VALUE", "sets a variable", 0, c_set, complete_vars },
    { "get", "NAME", "shows a variable", 0, c_get, complete_vars },
    { "toggle", "NAME", "switches a variable between 0 and 1", 0, c_toggle, complete_vars },
    { "reset", "NAME|all", "back to the default", 0, c_reset, complete_vars },
    { "find", "TEXT", "searches names and descriptions", 0, c_find, 0 },
    { "help", "[NAME]", "lists commands or explains one", 0, c_help, complete_names },
    { "exec", "FILE", "runs a file of commands", 0, c_exec, 0 },
    { "clear", "", "empties the console", 0, c_clear, 0 },
    { "echo", "TEXT", "prints text", 0, c_echo, 0 },
    { "filter", "[TEXT]", "shows only lines with this text", 0, c_filter, 0 },
    { "alias", "[NAME [COMMANDS]]", "names a list of commands, \"\" removes it", 0, c_alias, complete_aliases },
    { "bind", "[KEY [COMMANDS]]", "runs commands on a key, \"\" removes it", 0, c_bind, complete_keys },
    { "history", "[LINE]", "shows or adds to the input history", 0, c_history, 0 },
};

void console_init(void) {
    for (size_t i = 0; i < COUNT(g_builtin); i++) {
        const command *b = &g_builtin[i];
        cmd_register(b->name, b->usage, b->help, b->flags, b->fn, b->complete);
    }
    log_sink(add_text);
}

int cvar_save(const char *path) {
    char temp[4096];
    if (snprintf(temp, sizeof temp, "%s.tmp", path) >= (int)sizeof temp) return -1;
    FILE *f = fopen(temp, "wb");
    if (!f) return -1;
    char num[32], name[16], text[LINE_MAX_BYTES * 2 + 8];
    for (int i = 0; i < g_var_count; i++) {
        const cvar *v = g_vars[i];
        if (v->flags & CVAR_SAVE && !(v->flags & CVAR_READONLY) && *v->value != v->fallback) fprintf(f, "set %s %s\n", v->name, number_text(*v->value, num));
    }
    for (int i = 0; i < g_alias_count; i++) { text[0] = 0; quote(text, sizeof text, g_aliases[i].text); fprintf(f, "alias %s %s\n", g_aliases[i].name, text); }
    for (int k = 1; k < MAX_KEYS; k++) if (g_binds[k]) { text[0] = 0; quote(text, sizeof text, g_binds[k]); fprintf(f, "bind %s %s\n", key_name(k, name), text); }
    for (int i = 0; i < g_history_count; i++) { text[0] = 0; quote(text, sizeof text, g_history[i]); fprintf(f, "history %s\n", text); }
    const int bad = ferror(f);
    if (fclose(f) || bad || rename(temp, path)) { remove(temp); return -1; }
    return 0;
}

/* --- line editing --- */

static void set_input(const char *text) {
    copy_text(g_input, sizeof g_input, text);
    g_len = g_cursor = (int)strlen(g_input);
}
static void clear_input(void) { g_input[0] = 0; g_len = g_cursor = 0; }
static void erase(int from, int to) {
    memmove(g_input + from, g_input + to, (size_t)(g_len - to) + 1);
    g_len -= to - from;
    g_cursor = from;
}
static int insert(const char *text, int n) {
    if (g_len + n >= (int)sizeof g_input) return 0;
    memmove(g_input + g_cursor + n, g_input + g_cursor, (size_t)(g_len - g_cursor) + 1);
    memcpy(g_input + g_cursor, text, (size_t)n);
    g_len += n;
    g_cursor += n;
    return 1;
}
static int step_left(int at) { if (at) do at--; while (at && is_tail(g_input[at])); return at; }
static int step_right(int at) { if (at < g_len) do at++; while (at < g_len && is_tail(g_input[at])); return at; }

const char *console_input(int *cursor) {
    if (cursor) *cursor = g_cursor;
    return g_input;
}

void console_text(const char *utf8) {
    g_cycle.active = 0;
    while (*utf8) {
        const int n = utf8_len(utf8);
        if (!n) { utf8++; continue; }
        const int control = (u8)utf8[0] < 0x20 || utf8[0] == 0x7f || ((u8)utf8[0] == 0xc2 && (u8)utf8[1] < 0xa0);
        if (!control && !insert(utf8, n)) return;
        utf8 += n;
    }
}

/* --- completion --- */

static int by_text(const void *a, const void *b) { return strcmp(a, b); }

static int gather(cmd_complete_fn fn, const char *prefix, int anywhere, int n) {
    const char *name;
    for (int i = 0; n < MAX_MATCHES && i < 65536 && fn(i, &name); i++) {
        if (!name || strlen(name) >= MATCH_BYTES) continue;
        if (anywhere ? contains(name, prefix) : starts_with(name, prefix)) copy_text(g_match[n++], MATCH_BYTES, name);
    }
    return n;
}

static const cvar *g_value_var;
static int complete_value(int index, const char **out) {
    static char text[32];
    if (index > 1) return 0;
    if (g_value_var->flags & CVAR_BOOL) *out = index ? "1" : "0";
    else *out = number_text(index ? g_value_var->fallback : *g_value_var->value, text);
    return 1;
}

/* Finds the word under the cursor and fills g_match with what could stand there */
static int find_matches(const char *forced_prefix, int *start) {
    int command_start = 0, word = 0, in_word = 0, quoted = 0, words = 0;
    for (int i = 0; i < g_cursor; i++) {
        const char ch = g_input[i];
        if (quoted && ch == '\\' && i + 1 < g_cursor) { i++; continue; }
        if (ch == '"') quoted = !quoted;
        if (!quoted && ch == ';') { command_start = i + 1; in_word = words = 0; continue; }
        if (!quoted && (ch == ' ' || ch == '\t')) { in_word = 0; continue; }
        if (!in_word) { in_word = 1; word = i; words++; }
    }
    if (!in_word) { word = g_cursor; words++; }
    *start = word;
    char prefix[MATCH_BYTES];
    const int skip = word < g_cursor && g_input[word] == '"';
    const int n = g_cursor - word - skip;
    if (n >= MATCH_BYTES) return 0;
    memcpy(prefix, g_input + word + skip, (size_t)n);
    prefix[n] = 0;
    if (forced_prefix) copy_text(prefix, sizeof prefix, forced_prefix);

    cmd_complete_fn fn = complete_names;
    if (words > 1) {
        char name[MATCH_BYTES];
        int a = command_start, k = 0;
        while (g_input[a] == ' ' || g_input[a] == '\t') a++;
        while (a < word && g_input[a] != ' ' && g_input[a] != '\t' && k < MATCH_BYTES - 1) name[k++] = g_input[a++];
        name[k] = 0;
        const command *c = cmd_find(name);
        const cvar *v = cvar_find(name);
        fn = c ? c->complete : 0;
        /* The own commands know which argument they complete */
        for (size_t i = 0; c && i < COUNT(g_builtin); i++) if (c->fn == g_builtin[i].fn && words > 2) fn = c->fn == c_bind || c->fn == c_alias ? complete_names : 0;
        if (!c && v && words == 2) { g_value_var = v; fn = complete_value; }
    }
    if (!fn) return 0;
    int found = gather(fn, prefix, 0, 0);
    if (!found && prefix[0]) found = gather(fn, prefix, 1, 0);
    qsort(g_match, (size_t)found, MATCH_BYTES, by_text);
    int unique = 0;
    for (int i = 0; i < found; i++) if (!unique || strcmp(g_match[unique - 1], g_match[i])) memmove(g_match[unique++], g_match[i], MATCH_BYTES);
    return unique;
}

static void replace_word(int start, const char *text, int finished) {
    char word[MATCH_BYTES + 4];
    const int quotes = strpbrk(text, " ;\t") != 0;
    const int n = snprintf(word, sizeof word, "%s%s%s%s", quotes ? "\"" : "", text, quotes && finished ? "\"" : "", finished && g_cursor == g_len ? " " : "");
    if (g_len - (g_cursor - start) + n >= (int)sizeof g_input) return;
    erase(start, g_cursor);
    insert(word, n);
}

static void complete(void) {
    int start;
    if (g_cycle.active) {
        const int n = find_matches(g_cycle.prefix, &start);
        if (!n) { g_cycle.active = 0; return; }
        g_cycle.index = (g_cycle.index + 1) % n;
        replace_word(g_cycle.start, g_match[g_cycle.index], 0);
        return;
    }
    const int n = find_matches(0, &start);
    if (!n) return;
    if (n == 1) { replace_word(start, g_match[0], 1); return; }
    int common = (int)strlen(g_match[0]);
    for (int i = 1; i < n; i++) for (int k = 0; k < common; k++) if (lower(g_match[i][k]) != lower(g_match[0][k])) { common = k; break; }
    while (common && is_tail(g_match[0][common])) common--;
    const int quoted = start < g_cursor && g_input[start] == '"';
    const int typed = g_cursor - start - quoted;
    if (common > typed) {
        char text[MATCH_BYTES];
        copy_text(text, (size_t)common + 1, g_match[0]);
        replace_word(start, text, 0);
        return;
    }
    memcpy(g_cycle.prefix, g_input + start + quoted, (size_t)typed);
    g_cycle.prefix[typed] = 0;
    g_cycle.active = 1;
    g_cycle.start = start;
    g_cycle.index = 0;
    replace_word(start, g_match[0], 0);
}

int console_suggestions(const char **out, int max) {
    int start;
    if (!g_len) return 0;
    const int n = find_matches(g_cycle.active ? g_cycle.prefix : 0, &start);
    /* While cycling, the window follows the chosen candidate */
    const int first = g_cycle.active && g_cycle.index >= max ? g_cycle.index - max + 1 : 0;
    int k = 0;
    for (; k < max && first + k < n; k++) out[k] = g_match[first + k];
    return k;
}

void console_key_press(console_key key) {
    if (key != CK_TAB && key != CK_PAGE_UP && key != CK_PAGE_DOWN) g_cycle.active = 0;
    switch (key) {
    case CK_ENTER: {
        char line[LINE_MAX_BYTES];
        memcpy(line, g_input, sizeof line);
        clear_input();
        g_scroll = 0;
        if (line[strspn(line, " \t")]) {
            console_print("> %s", line);
            history_add(line);
            console_exec(line);
        }
        g_history_at = g_history_count;
        break;
    }
    case CK_BACKSPACE: erase(step_left(g_cursor), g_cursor); break;
    case CK_DELETE: erase(g_cursor, step_right(g_cursor)); break;
    case CK_LEFT: g_cursor = step_left(g_cursor); break;
    case CK_RIGHT: g_cursor = step_right(g_cursor); break;
    case CK_HOME: g_cursor = 0; break;
    case CK_END: g_cursor = g_len; break;
    case CK_UP:
        if (!g_history_at) break;
        if (g_history_at == g_history_count) memcpy(g_stash, g_input, sizeof g_stash);
        set_input(g_history[--g_history_at]);
        break;
    case CK_DOWN:
        if (g_history_at >= g_history_count) break;
        g_history_at++;
        set_input(g_history_at == g_history_count ? g_stash : g_history[g_history_at]);
        break;
    case CK_TAB: complete(); break;
    case CK_PAGE_UP: g_scroll += maxi(g_page - 1, 1); break;            /* console_lines clamps */
    case CK_PAGE_DOWN: g_scroll = maxi(g_scroll - maxi(g_page - 1, 1), 0); break;
    case CK_WORD_BACKSPACE: {
        int at = g_cursor;
        while (at && g_input[at - 1] == ' ') at--;
        while (at && g_input[at - 1] != ' ') at--;
        erase(at, g_cursor);
        break;
    }
    case CK_CLEAR_LINE: clear_input(); break;
    }
}
