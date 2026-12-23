#include "ui/online_data.h"
#include "ui/textedit.h"
#include "net/secure.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int text_clean(char *out, size_t size, const char *in) {
    size_t n = 0;
    int space = 0;
    if (!size) return 0;
    while (*in) {
        const char *at = in;
        const u32 c = text_next(&in);
        if (c <= 0x20 || c == 0x7f || c == 0xa0) { space = n > 0; continue; }
        const int ok = text_printable(c);
        const size_t len = ok ? (size_t)(in - at) : 1;
        if (n + (size_t)space + len >= size) break;
        if (space) out[n++] = ' ';
        space = 0;
        if (ok) memcpy(out + n, at, len); else out[n] = '?';
        n += len;
    }
    out[n] = 0;
    return (int)n;
}

/* --- addresses --- */

static int all_of(const char *s, const char *set) { return s[strspn(s, set)] == 0; }

static address_state parse_port(const char *s, u16 *port, const char **why) {
    if (!*s) { *why = "The port is still missing, for example :24642."; return ADDRESS_UNFINISHED; }
    if (!all_of(s, "0123456789")) { *why = "The port behind the colon is a number."; return ADDRESS_WRONG; }
    const size_t n = strlen(s);
    const long v = n > 5 ? 99999 : strtol(s, 0, 10);
    if (v < 1 || v > 65535) { *why = "Ports go from 1 to 65535."; return ADDRESS_WRONG; }
    *port = (u16)v;
    return ADDRESS_OK;
}

static address_state parse_v6(const char *s, const char **why) {
    char number[64];
    struct in6_addr a;
    const size_t n = strcspn(s, "%");
    if (s[n] && (!s[n + 1] || strlen(s + n + 1) > 15 || strspn(s + n + 1, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != strlen(s + n + 1))) { *why = "Behind the % belongs a network device, such as eth0."; return ADDRESS_UNFINISHED; }
    if (n < sizeof number) {
        memcpy(number, s, n); number[n] = 0;
        if (inet_pton(AF_INET6, number, &a) == 1) return ADDRESS_OK;
        if (all_of(number, "0123456789abcdefABCDEF:.")) { *why = "This isn't a complete IPv6 address yet."; return ADDRESS_UNFINISHED; }
    }
    *why = "An IPv6 address has only the digits 0 to 9, a to f and colons.";
    return ADDRESS_WRONG;
}

static address_state parse_v4(const char *s, const char **why) {
    struct in_addr a;
    int dots = 0, value = 0, digits = 0;
    if (inet_pton(AF_INET, s, &a) == 1) return ADDRESS_OK;
    for (; *s; s++) {
        if (*s == '.') { if (!digits) goto wrong; dots++; value = digits = 0; continue; }
        value = value * 10 + *s - '0';
        if (++digits > 3 || value > 255) goto wrong;
    }
    if (dots < 3 || (dots == 3 && !digits)) { *why = "An address like 192.168.1.20 has four numbers."; return ADDRESS_UNFINISHED; }
wrong:
    *why = "An address like 192.168.1.20 has four numbers from 0 to 255.";
    return ADDRESS_WRONG;
}

static address_state parse_name(const char *s, const char **why) {
    int len = 0;
    char last = '.';
    for (const char *p = s; *p; p++) {
        if (*p == '.') {
            if (!len || last == '-') { *why = "There is something missing before a dot."; return ADDRESS_WRONG; }
            len = 0;
        } else {
            if (!isalnum((u8)*p) && *p != '-' && *p != '_') { *why = "A server's name has only letters, digits, dots and hyphens."; return ADDRESS_WRONG; }
            if (*p == '-' && !len) { *why = "No part of a name begins with a hyphen."; return ADDRESS_WRONG; }
            if (++len > 63) { *why = "No part of a name is longer than 63 letters."; return ADDRESS_WRONG; }
        }
        last = *p;
    }
    if (last == '-') { *why = "A name doesn't end with a hyphen."; return ADDRESS_UNFINISHED; }
    return ADDRESS_OK;
}

address_state address_parse(server_address *a, const char *text, u16 default_port, const char **why) {
    char s[256];
    const char *none;
    if (!why) why = &none;
    *why = "";
    *a = (server_address){ .port = default_port };
    while (isspace((u8)*text)) text++;
    size_t n = strlen(text);
    while (n && isspace((u8)text[n - 1])) n--;
    if (!n) return ADDRESS_EMPTY;
    if (n >= sizeof s) { *why = "That is too long for an address."; return ADDRESS_WRONG; }
    memcpy(s, text, n); s[n] = 0;
    char *host = s, *port = 0;
    address_state st;
    if (s[0] == '[') {
        char *end = strchr(s, ']');
        host = s + 1;
        if (!end) {
            st = parse_v6(host, why);
            if (st != ADDRESS_WRONG) { *why = "The bracket isn't closed yet: [address]:port."; st = ADDRESS_UNFINISHED; }
            return st;
        }
        *end = 0;
        if (end[1] == ':') port = end + 2;
        else if (end[1]) { *why = "Behind the bracket only :port can follow."; return ADDRESS_WRONG; }
        a->v6 = 1;
    } else {
        char *colon = strchr(s, ':');
        if (colon && strchr(colon + 1, ':')) a->v6 = 1;              /* two colons: a bare IPv6 address, its last group is no port */
        else if (colon) { *colon = 0; port = colon + 1; }
    }
    if (!*host) { *why = "The address before the port is missing."; return ADDRESS_WRONG; }
    if (strlen(host) >= sizeof a->host - 1) { *why = "That is too long for an address."; return ADDRESS_WRONG; }
    if ((st = a->v6 ? parse_v6(host, why) : all_of(host, "0123456789.") ? parse_v4(host, why) : parse_name(host, why)) == ADDRESS_WRONG) return st;
    if (port) {
        if (st == ADDRESS_UNFINISHED) return ADDRESS_WRONG;          /* a port follows, so the player is done with the first half */
        if ((st = parse_port(port, &a->port, why)) != ADDRESS_OK) return st;
    }
    if (st != ADDRESS_OK) return st;
    for (size_t i = 0; host[i]; i++) a->host[i] = (char)tolower((u8)host[i]);
    n = strlen(a->host);
    if (!a->v6 && a->host[n - 1] == '.') a->host[n - 1] = 0;
    return ADDRESS_OK;
}

void address_text(const server_address *a, u16 default_port, char *out, size_t size) {
    char port[8] = "";
    if (a->port != default_port) snprintf(port, sizeof port, ":%u", a->port);
    snprintf(out, size, a->v6 ? "[%s]%s" : "%s%s", a->host, port);
}

/* --- the book --- */

void book_reset(social_book *b, u16 default_port) {
    memset(b, 0, sizeof *b);
    b->host = (host_wish){ .slots = 8, .port = default_port };
}

static int printable(const char *s) { while (*s) if (!text_printable(text_next(&s))) return 0; return 1; }
static int whole(const char *s, i64 lo, i64 hi, i64 *out) {
    const size_t n = strlen(s);
    if (!n || n > 18 || !all_of(s, "0123456789")) return 0;
    *out = strtoll(s, 0, 10);
    return *out >= lo && *out <= hi;
}
static int hex_bytes(const char *s, u8 *out, size_t n) {
    if (strlen(s) != 2 * n || !all_of(s, "0123456789abcdef")) return 0;
    for (size_t i = 0; i < n; i++) { const char pair[3] = { s[2 * i], s[2 * i + 1], 0 }; out[i] = (u8)strtoul(pair, 0, 16); }
    return 1;
}

typedef struct reader { social_book *b; u16 port; int section; server_entry server; mute_entry mute; } reader;   /* section: 1 server, 2 mute */

static void section_end(reader *r) {
    social_book *const b = r->b;
    if (r->section == 1) {
        if (!r->server.address[0] || b->server_count == BOOK_SERVERS || book_find(b, r->server.address)) b->bad_lines++;
        else b->servers[b->server_count++] = r->server;
    }
    if (r->section == 2) {
        if ((!r->mute.id && !r->mute.name[0]) || b->mute_count == BOOK_MUTES) b->bad_lines++;
        else b->mutes[b->mute_count++] = r->mute;
    }
    r->section = 0;
    r->server = (server_entry){ 0 };
    r->mute = (mute_entry){ 0 };
}

static int read_line(reader *r, char *line) {                       /* 1 = understood */
    social_book *const b = r->b;
    i64 v;
    if (!line[0] || line[0] == '#') return 1;
    if (!strcmp(line, "[server]")) { section_end(r); r->section = 1; return 1; }
    if (!strcmp(line, "[mute]")) { section_end(r); r->section = 2; return 1; }
    char *value = strchr(line, '=');
    if (!value) return 0;
    *value++ = 0;
    #define IS(k) (!strcmp(line, k))
    #define FLAG(field) (whole(value, 0, 1, &v) ? (field) = (u8)v, 1 : 0)
    if (r->section == 1) {
        server_entry *const e = &r->server;
        if (IS("address")) {
            server_address a;
            if (address_parse(&a, value, r->port, 0) != ADDRESS_OK) return 0;
            address_text(&a, r->port, e->address, sizeof e->address);
            return 1;
        }
        if (IS("name")) return text_clean(e->name, sizeof e->name, value) > 0;
        if (IS("key")) return e->has_key = (u8)hex_bytes(value, e->key, sizeof e->key);
        if (IS("joined")) return whole(value, 0, INT64_MAX, &v) ? e->joined = v, 1 : 0;
        if (IS("favourite")) return FLAG(e->favourite);
        if (IS("password")) return strlen(value) < sizeof e->password && printable(value) ? snprintf(e->password, sizeof e->password, "%s", value), 1 : 0;
        return 0;
    }
    if (r->section == 2) {
        u8 id[8];
        if (IS("name")) return text_clean(r->mute.name, sizeof r->mute.name, value) > 0;
        if (IS("id")) { if (!hex_bytes(value, id, 8)) return 0; for (int i = 0; i < 8; i++) r->mute.id = r->mute.id << 8 | id[i]; return 1; }
        return 0;
    }
    if (IS("me")) return text_clean(b->me, sizeof b->me, value) > 0;
    if (IS("host.name")) return text_clean(b->host.name, sizeof b->host.name, value) > 0;
    if (IS("host.slots")) return whole(value, 2, 128, &v) ? b->host.slots = (int)v, 1 : 0;
    if (IS("host.port")) return whole(value, 1, 65535, &v) ? b->host.port = (int)v, 1 : 0;
    if (IS("host.pvp")) return FLAG(b->host.pvp);
    if (IS("host.raze")) return FLAG(b->host.raze);
    return 0;
    #undef FLAG
    #undef IS
}

void book_read(social_book *b, const char *data, size_t size, u16 default_port) {
    book_reset(b, default_port);
    reader r = { .b = b, .port = default_port };
    for (size_t at = 0; at < size;) {
        const char *end = memchr(data + at, '\n', size - at);
        const size_t len = end ? (size_t)(end - data) - at : size - at;
        char line[512];
        if (len >= sizeof line || memchr(data + at, 0, len)) b->bad_lines++;
        else {
            memcpy(line, data + at, len);
            line[len] = 0;
            if (len && line[len - 1] == '\r') line[len - 1] = 0;
            b->bad_lines += !read_line(&r, line);
        }
        at += len + 1;
    }
    section_end(&r);
    book_sort(b);
}

int book_load(social_book *b, const char *path, u16 default_port) {
    enum { MOST = 1 << 20 };
    book_reset(b, default_port);
    FILE *f = fopen(path, "rb");
    if (!f) return access(path, F_OK) ? 0 : -1;
    char *data = malloc(MOST);
    const size_t n = data ? fread(data, 1, MOST, f) : 0;
    const int bad = !data || ferror(f);
    fclose(f);
    if (!bad) book_read(b, data, n, default_port);
    free(data);
    return bad ? -1 : 0;
}

int book_save(social_book *b, const char *path) {
    char temp[640], aside[640];
    if (snprintf(temp, sizeof temp, "%s.new", path) >= (int)sizeof temp || snprintf(aside, sizeof aside, "%s.damaged", path) >= (int)sizeof aside) return -1;
    if (b->bad_lines) { (void)rename(path, aside); b->bad_lines = 0; }   /* perhaps the player can still mend it */
    (void)unlink(temp);
    const int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    FILE *f = fd < 0 ? 0 : fdopen(fd, "w");
    if (!f) { if (fd >= 0) close(fd); return -1; }
    fprintf(f, "# asm-surv: multiplayer. Passwords stand here only if you asked the game to keep them\n");
    if (b->me[0]) fprintf(f, "me=%s\n", b->me);
    if (b->host.name[0]) fprintf(f, "host.name=%s\n", b->host.name);
    fprintf(f, "host.slots=%d\nhost.port=%d\nhost.pvp=%d\nhost.raze=%d\n", b->host.slots, b->host.port, b->host.pvp, b->host.raze);
    for (int i = 0; i < b->server_count; i++) {
        const server_entry *e = &b->servers[i];
        fprintf(f, "\n[server]\naddress=%s\n", e->address);
        if (e->name[0]) fprintf(f, "name=%s\n", e->name);
        if (e->has_key) { fprintf(f, "key="); for (int k = 0; k < SERVER_KEY; k++) fprintf(f, "%02x", e->key[k]); fprintf(f, "\n"); }
        fprintf(f, "joined=%lld\nfavourite=%d\n", (long long)e->joined, e->favourite);
        if (e->password[0]) fprintf(f, "password=%s\n", e->password);
    }
    for (int i = 0; i < b->mute_count; i++) {
        fprintf(f, "\n[mute]\nid=%016llx\n", (unsigned long long)b->mutes[i].id);
        if (b->mutes[i].name[0]) fprintf(f, "name=%s\n", b->mutes[i].name);
    }
    const int bad = fflush(f) | ferror(f) | fsync(fd);
    if (fclose(f) | bad || rename(temp, path)) { (void)unlink(temp); return -1; }
    return 0;
}

server_entry *book_find(social_book *b, const char *address) {
    for (int i = 0; i < b->server_count; i++) if (!strcmp(b->servers[i].address, address)) return &b->servers[i];
    return 0;
}
void book_remove(social_book *b, server_entry *e) {
    const int i = (int)(e - b->servers);
    memmove(e, e + 1, sizeof *e * (size_t)(b->server_count - i - 1));
    memset(&b->servers[--b->server_count], 0, sizeof *e);           /* it may have held a password */
}
server_entry *book_add(social_book *b, const char *address) {
    server_entry *e = book_find(b, address);
    if (e) return e;
    if (b->server_count == BOOK_SERVERS) {
        for (int i = 0; i < b->server_count; i++) if (!b->servers[i].favourite && (!e || b->servers[i].joined < e->joined)) e = &b->servers[i];
        if (!e) return 0;
        book_remove(b, e);
    }
    e = &b->servers[b->server_count++];
    *e = (server_entry){ 0 };
    snprintf(e->address, sizeof e->address, "%s", address);
    return e;
}
static int by_joined(const void *x, const void *y) {
    const server_entry *a = x, *b = y;
    if (a->joined != b->joined) return a->joined < b->joined ? 1 : -1;
    const int n = strcasecmp(a->name, b->name);
    return n ? n : strcmp(a->address, b->address);
}
void book_sort(social_book *b) { qsort(b->servers, (size_t)b->server_count, sizeof *b->servers, by_joined); }

static int mute_at(const social_book *b, u64 id, const char *name) {
    for (int i = 0; i < b->mute_count; i++) if (id ? b->mutes[i].id == id : !b->mutes[i].id && !strcmp(b->mutes[i].name, name)) return i;
    return -1;
}
int book_muted(const social_book *b, u64 id, const char *name) { return mute_at(b, id, name) >= 0; }
void book_mute(social_book *b, u64 id, const char *name, int on) {
    const int at = mute_at(b, id, name);
    if (on == (at >= 0) || (!id && !name[0])) return;
    if (!on) { memmove(b->mutes + at, b->mutes + at + 1, sizeof *b->mutes * (size_t)(b->mute_count - at - 1)); b->mute_count--; return; }
    if (b->mute_count == BOOK_MUTES) { memmove(b->mutes, b->mutes + 1, sizeof *b->mutes * (BOOK_MUTES - 1)); b->mute_count--; }
    mute_entry *const m = &b->mutes[b->mute_count++];
    m->id = id;
    text_clean(m->name, sizeof m->name, name);
}

/* --- chat --- */

int chat_add(chat_log *l, talk_kind kind, const char *name, const char *text, int mine, float now) {
    chat_line in = { .kind = (u8)kind, .mine = (u8)mine, .time = now };
    if (!text_clean(in.text, sizeof in.text, text)) return 0;
    if (kind != TALK_NEWS && !text_clean(in.name, sizeof in.name, name)) snprintf(in.name, sizeof in.name, "?");
    l->lines[l->total++ % CHAT_LINES] = in;
    return 1;
}
const chat_line *chat_back(const chat_log *l, u32 back) { return back < l->total && back < CHAT_LINES ? &l->lines[(l->total - 1 - back) % CHAT_LINES] : 0; }

void talk_said(talkers *t, u32 who, const char *text, float now) { if (who < COUNT(t->until)) t->until[who] = now + clampf(0.06f * (float)strlen(text), 1.5f, 6); }
float talk_left(const talkers *t, u32 who, float now) { return who < COUNT(t->until) ? maxf(t->until[who] - now, 0) : 0; }
int chat_hear(chat_log *l, talkers *t, const social_book *b, talk_kind kind, u32 who, u64 id, const char *name, const char *text, int mine, float now) {
    if (kind != TALK_NEWS && book_muted(b, id, name)) return 0;
    if (!chat_add(l, kind, name, text, mine, now)) return 0;
    if (kind != TALK_NEWS) talk_said(t, who, text, now);
    return 1;
}

void chat_rate_reset(chat_rate *r, float now) { *r = (chat_rate){ CHAT_BURST, now }; }
float chat_rate_wait(chat_rate *r, float now) {
    r->tokens = minf(r->tokens + maxf(now - r->last, 0) / CHAT_EVERY, CHAT_BURST);
    r->last = now;
    return r->tokens >= 1 ? 0 : (1 - r->tokens) * CHAT_EVERY;
}
int chat_rate_take(chat_rate *r, float now) { if (chat_rate_wait(r, now) > 0) return 0; r->tokens -= 1; return 1; }

/* --- failures --- */

failure failure_of(int reason, int was_playing) {
    switch (reason) {
    case NET_TIMEOUT:
        if (was_playing) return (failure){ "CONNECTION LOST", "The server stopped answering.", "Your network or the server went away. Try to join again in a moment." };
        return (failure){ "NO ANSWER", "Nobody answered at this address.", "Check the address and the port. The server may be switched off, or the router in front of it doesn't let the UDP port through; its owner can check that." };
    case NET_CLOSED: return (failure){ "DISCONNECTED", "The server ended the connection and gave no reason.", "Try to join again." };
    case NET_KICKED: return (failure){ "YOU WERE SENT OUT", "Whoever runs this server, or its protection against cheats, has removed you.", "This is no ban: you can join again. Better ask the owner first what was wrong." };
    case NET_SHUTDOWN: return (failure){ "SERVER CLOSED", "The server has shut down.", "Perhaps it only restarts. Try again in a few minutes." };
    case NET_FULL: return (failure){ "SERVER FULL", "Every place on this server is taken.", "Wait until somebody leaves, then try again." };
    case NET_BUSY: return (failure){ "NOT YET", "Your character is still in the world from last time, or too many connections come from your address.", "Wait half a minute, then try again." };
    case NET_VERSION: return (failure){ "ANOTHER VERSION", "This server runs another version of the game.", "Both sides need the same version. Update whichever is older, yours or the server's." };
    case NET_CONTENT: return (failure){ "OTHER GAME FILES", "The server's items, recipes or landscape differ from yours.", "Both sides need the same game files. If you changed yours, put the original ones back or install the game again." };
    case NET_PASSWORD: return (failure){ "WRONG PASSWORD", "The server didn't accept the password.", "Capital and small letters count. If you don't know the password, ask the server's owner." };
    case NET_WORK: return (failure){ "TURNED AWAY", "The server asks newcomers for a calculation, and this one wasn't done in time.", "Try again. Close other programs if this computer is very busy." };
    case NET_BANNED: return (failure){ "YOU ARE BANNED", "The owner of this server doesn't let you in.", "Only the owner can lift the ban." };
    case NET_KEY_CHANGED: return (failure){ "THIS IS NOT THE SERVER YOU KNOW", "The server at this address has another key than last time.", "Don't join before its owner has confirmed the new fingerprint." };
    case NET_PROTOCOL: return (failure){ "GARBLED DATA", "The other side sent something the game doesn't understand.", "Check that a server of this game runs at the address, and that both have the same version." };
    case NET_LOOKUP: return (failure){ "NAME NOT FOUND", "There is no address for this name.", "Check the spelling and that you are online. The numbers of the address work without a name." };
    case FAIL_LOCAL: return (failure){ "THAT DIDN'T START", "The game could not be opened.", "" };
    default: return (failure){ "DISCONNECTED", "The connection ended.", "Try to join again." };
    }
}

void fingerprint(const u8 key[SERVER_KEY], char line1[40], char line2[40]) {
    for (int half = 0; half < 2; half++) {
        char *p = half ? line2 : line1;
        for (int i = 0; i < 16; i++) p += sprintf(p, i % 2 && i < 15 ? "%02x " : "%02x", key[half * 16 + i]);
    }
}
