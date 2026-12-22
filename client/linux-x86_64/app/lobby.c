#include "app/lobby.h"
#include "net/host.h"
#include "net/proto.h"
#include <stdio.h>
#include <stdlib.h>

enum { WATCHED = BOOK_SERVERS + 1, FOUND = 64, ADDRESSES = 3 };
#define ASK_EVERY 4.0f              /* seconds, each server */
#define ASK_SPACE 0.15f             /* between two questions: host.c remembers the last 8 */
#define PATIENCE 2.5f

typedef struct watch { lobby_info info; net_lookup *lookup; net_addr addr[ADDRESSES]; int count, turn; float asked, first, heard; u32 seen; u8 used; } watch;
typedef struct found { lobby_info info; float heard; } found;
static struct { host *h; int failed; u32 frame; float next, called; watch w[WATCHED]; found lan[FOUND]; int lan_count; } l;

static void fill(lobby_info *out, const host_info *in) {
    out->state = LOBBY_THERE;
    text_clean(out->name, sizeof out->name, in->name);
    memcpy(out->key, in->key, SERVER_KEY);
    out->players = in->players; out->slots = in->slots; out->password = in->password;
    out->same_version = in->version == SEC_VERSION; out->same_content = in->same_content;
    out->ping_ms = in->ping_ms;
}

static void heard(const host_info *in) {
    int ours = 0;
    for (int i = 0; i < WATCHED; i++) for (int k = 0; l.w[i].used && k < l.w[i].count; k++) if (net_addr_same(&l.w[i].addr[k], &in->addr)) { fill(&l.w[i].info, in); l.w[i].heard = g.time; ours = 1; }
    if (ours) return;
    found *f = 0;
    for (int i = 0; i < l.lan_count; i++) if (!memcmp(l.lan[i].info.key, in->key, SERVER_KEY)) f = &l.lan[i];
    if (!f && l.lan_count == FOUND) return;
    if (!f) {
        char text[128];
        server_address a;
        f = &l.lan[l.lan_count++];
        *f = (found){ 0 };
        net_addr_text(&in->addr, text, sizeof text);
        if (address_parse(&a, text, PROTO_PORT, 0) == ADDRESS_OK) address_text(&a, PROTO_PORT, f->info.address, sizeof f->info.address);
    }
    fill(&f->info, in);
    f->heard = g.time;
}

static void forget(watch *w) { net_lookup_free(w->lookup); *w = (watch){ 0 }; }

static void open_socket(void) {
    static sec_identity nobody;                         /* questions carry no name; host.c only wants one */
    host_config cfg;
    if (l.failed) return;
    l.failed = 1;
    if (sec_init()) return;
    sec_identity_make(&nobody);
    host_defaults(&cfg, 0);
    cfg.identity = &nobody;
    proto_app_hash(&g.c, cfg.app_hash);
    l.h = host_create(&cfg);
    l.failed = !l.h;
}

void lobby_frame(int lan) {
    l.frame++;
    if (!l.h) open_socket();
    if (!l.h) return;
    host_event e;
    host_update(l.h);
    while (host_next(l.h, &e)) if (e.type == HOST_FOUND) heard(e.info);
    watch *due = 0;
    for (int i = 0; i < WATCHED; i++) {
        watch *const w = &l.w[i];
        if (!w->used) continue;
        if (l.frame - w->seen > 2) { forget(w); continue; }
        if (w->lookup) {
            const int n = net_lookup_poll(w->lookup, w->addr, ADDRESSES);
            if (n) { net_lookup_free(w->lookup); w->lookup = 0; w->count = maxi(n, 0); if (n < 0) w->info.state = LOBBY_NO_NAME; }
        }
        if (w->count && (!due || w->asked < due->asked)) due = w;
        if (w->first > 0 && g.time - maxf(w->first, w->heard + ASK_EVERY) > PATIENCE) w->info.state = LOBBY_SILENT;
    }
    if (due && g.time > l.next && (due->asked <= 0 || g.time - due->asked > ASK_EVERY)) {
        host_query(l.h, &due->addr[due->turn++ % due->count]);
        due->asked = g.time;
        if (due->turn >= due->count && due->first <= 0) due->first = g.time;
        else if (due->first <= 0) due->asked = g.time - ASK_EVERY;       /* the name has another address: ask there at once */
        l.next = g.time + ASK_SPACE;
    } else if (lan && g.time > l.next && (l.called <= 0 || g.time - l.called > 2.5f)) {
        host_discover(l.h, PROTO_PORT);
        l.called = g.time;
        l.next = g.time + ASK_SPACE;
    }
    for (int i = 0; i < l.lan_count; i++) if (g.time - l.lan[i].heard > 9) l.lan[i--] = l.lan[--l.lan_count];
    host_flush(l.h);
}

void lobby_close(void) {
    for (int i = 0; i < WATCHED; i++) if (l.w[i].used) forget(&l.w[i]);
    host_destroy(l.h);
    memset(&l, 0, sizeof l);
}

static watch *watched(const char *address) { for (int i = 0; i < WATCHED; i++) if (l.w[i].used && !strcmp(l.w[i].info.address, address)) return &l.w[i]; return 0; }

const lobby_info *lobby_watch(const char *address) {
    watch *w = watched(address);
    if (!w) {
        for (int i = 0; i < WATCHED && !w; i++) if (!l.w[i].used) w = &l.w[i];
        if (!w) return 0;
        *w = (watch){ .used = 1, .info.state = LOBBY_ASKING };
        snprintf(w->info.address, sizeof w->info.address, "%s", address);
        w->lookup = net_lookup_start(address, PROTO_PORT);
        if (!w->lookup) w->info.state = LOBBY_NO_NAME;
    }
    w->seen = l.frame;
    return &w->info;
}
const lobby_info *lobby_known(const char *address) {
    const watch *w = watched(address);
    if (w) return w->heard > 0 ? &w->info : 0;
    for (int i = 0; i < l.lan_count; i++) if (!strcmp(l.lan[i].info.address, address)) return &l.lan[i].info;
    return 0;
}

static int by_name(const void *a, const void *b) {
    const lobby_info *x = a, *y = b;
    const int n = strcasecmp(x->name, y->name);
    return n ? n : memcmp(x->key, y->key, SERVER_KEY);
}
int lobby_lan(lobby_info *out, int max) {
    const int n = mini(l.lan_count, max);
    for (int i = 0; i < n; i++) out[i] = l.lan[i].info;
    qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}
