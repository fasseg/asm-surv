/* Multiplayer on the screen. Texts from the network pass text_clean before they are kept and are only ever drawn,
 * never used as a format and never given to the console. */
#include "ui/online.h"
#include "app/lobby.h"
#include "app/online.h"
#include "net/proto.h"
#include "net/secure.h"
#include "ui/screens.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <time.h>

static_assert((int)PLAYER_NAME == (int)PROTO_NAME, "a name is as long as the protocol takes it");

online_feed online_now;
static social_book book; static char book_path[560], session_name[PLAYER_NAME];
static int book_open, book_dirty, book_failed;

typedef enum field_id { F_NONE, F_ME, F_ADDRESS, F_HOST_NAME, F_HOST_PASSWORD, F_HOST_PORT, F_HOST_SEED, F_DIALOG, F_CHAT } field_id;
typedef enum dialog_id { DLG_NONE, DLG_PASSWORD, DLG_KEY, DLG_FAIL, DLG_RENAME, DLG_REMOVE, DLG_KICK, DLG_BAN } dialog_id;
static field_id focus;
static dialog_id dialog;

/* The server being joined. The password lives here only until the join has ended one way or the other */
static struct { char address[ADDRESS_TEXT], name[SERVER_NAME], password[PASSWORD_SIZE]; int keep, wrong, active; } trying;
static struct { int reason, playing; char said[160]; } failed;
static struct { u8 old_key[32], new_key[32]; int known, sure; } change;
static struct { u32 slot; u64 id; char name[PLAYER_NAME]; } asked;

social_book *online_book(void) { return &book; }
const char *online_player_name(void) { return session_name[0] ? session_name : book.me[0] ? book.me : "Survivor"; }
const char *online_server_name(void) { return online_now.server[0] ? online_now.server : trying.name[0] ? trying.name : trying.address; }

static void book_write(void) {
    book_dirty = 0;
    if (!book_open) return;
    book_failed = book_save(&book, book_path);
    if (book_failed) log_msg("could not write %s", book_path);
}

/* --- pieces of the pages --- */

/* A field of a page. While a dialog is open the page's fields rest */
static dialog_id dialog_drawn;                       /* the one of the frame before */
static int field(rect r, char *text, int size, field_id id, const char *placeholder, u32 flags) {
    int on = focus == id;
    if (dialog && id != F_DIALOG) { on = 0; (void)ui_field_as(r, text, size, &on, placeholder, flags); return 0; }
    const int before = on, enter = ui_field_as(r, text, size, &on, placeholder, flags);
    if (id == F_DIALOG && dialog != dialog_drawn) return 0;   /* the click that opened the dialog is no click beside its field */
    if (on) focus = id; else if (before && focus == id) focus = F_NONE;
    return enter;
}
static void tab_order(const field_id *ids, int n) {
    if (dialog || !ui_key(K_TAB)) return;
    int at = -1;
    for (int i = 0; i < n; i++) if (ids[i] == focus) at = i;
    focus = ids[(at + (ui.shift ? n - (at >= 0) : 1)) % n];
}
/* The one thing a page is for */
static int main_button(rect r, const char *label, int enabled) {
    const int h = enabled && ui_hover(r);
    if (!enabled) return ui_button(r, label, 0);
    ui_gradient(r, h ? RGBA(214, 128, 48, 245) : RGBA(186, 108, 38, 235), h ? RGBA(172, 96, 32, 245) : RGBA(146, 80, 26, 235), 2);
    ui_border(r, h ? RGBA(255, 206, 150, 255) : RGBA(226, 142, 58, 160), 2, 1);
    ui_text(r.x + r.w * 0.5f, r.y + (r.h - 24) * 0.5f, 20, RGBA(255, 248, 236, 255), CENTER, label);
    if (h && ui.pressed & 1) { ui_beep(1); return 1; }
    return 0;
}
static void padlock(float x, float y, color c) {
    ui_arc(x + 7, y + 5, 5.5f, 2, 0, 1, c);
    ui_box((rect){ x, y + 7, 14, 11 }, c, 2);
}
static void badge(float x, float y, float a) { ui_text(x, y, 13, fade(C_ACCENT, a), LEFT, "admin"); }
static color ping_color(int ms) { return ms < 90 ? C_GOOD : ms < 180 ? C_TEXT : ms < 320 ? C_ACCENT : C_BAD; }
static void section(float x, float y, float w, const char *title, const char *right) {
    const float used = ui_head(x, y, 21, 0.08f, RGBA(214, 190, 156, 255), LEFT, title), more = right[0] ? ui_width(right, 15) + 16 : 0;
    ui_box((rect){ x + used + 16, y + 13, maxf(w - used - 16 - more, 0), 1 }, RGBA(255, 255, 255, 30), 0);
    if (more > 0) ui_text(x + w, y + 4, 15, C_DIM, RIGHT, right);
}

/* --- joining --- */

static void forget_password(void) { sec_wipe(trying.password, sizeof trying.password); trying.keep = trying.wrong = 0; }

static void go_in(void) {
    const server_entry *e = book_find(&book, trying.address);
    dialog = DLG_NONE; focus = F_NONE;
    trying.active = 1;
    if (book_dirty) book_write();
    const online_options o = { .address = trying.address, .name = online_player_name(), .password = trying.password, .pinned = e && e->has_key ? e->key : 0 };
    game_online(&o);
}

static void key_changed(const u8 *old_key, const u8 *new_key) {
    change.sure = 0;
    change.known = new_key != 0;
    memcpy(change.old_key, old_key, 32);
    if (new_key) memcpy(change.new_key, new_key, 32);
    dialog = DLG_KEY; focus = F_NONE;
    ui_beep(2);
}

static void ask_password(int wrong) { trying.wrong = wrong; dialog = DLG_PASSWORD; focus = F_DIALOG; }

static void join(const char *address, const char *name) {
    const lobby_info *seen = lobby_known(address);
    const server_entry *e = book_find(&book, address);
    forget_password();
    snprintf(trying.address, sizeof trying.address, "%s", address);
    snprintf(trying.name, sizeof trying.name, "%s", name && name[0] ? name : seen && seen->name[0] ? seen->name : address);
    if (e && e->has_key && seen && memcmp(e->key, seen->key, 32)) { key_changed(e->key, seen->key); return; }
    if (e && e->password[0]) { snprintf(trying.password, sizeof trying.password, "%s", e->password); trying.keep = 1; }
    else if (seen && seen->password) { ask_password(0); return; }
    go_in();
}

void online_joined(const u8 key[32]) {
    lessons_enter(key);
    if (!trying.active) return;
    server_entry *e = key ? book_add(&book, trying.address) : 0;
    if (e) {
        if (!e->name[0] && strcmp(trying.name, trying.address)) snprintf(e->name, sizeof e->name, "%s", trying.name);
        memcpy(e->key, key, 32); e->has_key = 1;
        e->joined = (i64)time(0);
        sec_wipe(e->password, sizeof e->password);
        if (trying.keep) memcpy(e->password, trying.password, sizeof e->password);
        book_sort(&book);
        book_write();
    }
    forget_password();
}

void online_show_failure(int reason, int was_playing, const char *text) {
    failed.reason = reason; failed.playing = was_playing;
    text_clean(failed.said, sizeof failed.said, text ? text : "");
    if (reason != FAIL_LOCAL && !strcmp(failed.said, net_reason_text(reason))) failed.said[0] = 0;
    dialog = DLG_FAIL; focus = F_NONE;
    ui_beep(2);
}
void online_show_key_change(const u8 old_key[32], const u8 new_key[32]) { key_changed(old_key, new_key); }

static void offer_last(void);
static int page;                                     /* 0 join, 1 host */
void online_ended(int reason, int was_playing, const char *text) {
    const int ours = trying.active;
    trying.active = 0;
    g.win = WIN_ONLINE;
    dialog = DLG_NONE; focus = F_NONE;
    if (ours) page = 0;
    if (book_open) offer_last();
    if (reason == NET_OK) { forget_password(); return; }
    if (ours && reason == NET_PASSWORD) { const int had = trying.password[0] != 0; sec_wipe(trying.password, sizeof trying.password); ask_password(had); return; }
    if (ours && reason == NET_KEY_CHANGED) {
        const server_entry *e = book_find(&book, trying.address);
        const lobby_info *seen = lobby_known(trying.address);
        if (e) { key_changed(e->key, seen && memcmp(seen->key, e->key, 32) ? seen->key : 0); return; }
    }
    if (reason != NET_TIMEOUT && reason != NET_FULL && reason != NET_BUSY && reason != NET_SHUTDOWN) forget_password();   /* those are tried again as they are */
    online_show_failure(reason, was_playing, text);
}

/* --- the page: join --- */

static char address[ADDRESS_TEXT], picked[ADDRESS_TEXT], renamed[SERVER_NAME];
static float list_scroll;
static char last_address[ADDRESS_TEXT];

void online_going(const char *to) { snprintf(last_address, sizeof last_address, "%s", to); }

/* The server played last stands in the field, unless the list has it anyway */
static void offer_last(void) {
    const server_entry *late = 0;
    for (int i = 0; i < book.server_count; i++) if (book.servers[i].joined > 0 && (!late || book.servers[i].joined > late->joined)) late = &book.servers[i];
    const char *const last = last_address[0] ? last_address : late ? late->address : "";
    const server_entry *const e = book_find(&book, last);
    if (address[0] || !last[0] || (e && e->favourite)) return;
    snprintf(address, sizeof address, "%s", last);
}

void online_open(void) {
    if (!book_open) { book_open = 1; if (book_load(&book, book_path, PROTO_PORT)) { log_msg("could not read %s", book_path); book_open = 0; book_failed = 1; } }
    dialog = DLG_NONE; focus = F_NONE; list_scroll = 0; page = 0;
    picked[0] = 0;
    for (int i = 0; i < book.server_count && !picked[0]; i++) if (book.servers[i].favourite) snprintf(picked, sizeof picked, "%s", book.servers[i].address);
    if (!picked[0]) focus = F_ADDRESS;
    offer_last();
}

typedef struct row { const char *address, *name; const lobby_info *seen; const server_entry *entry; } row;

static void row_draw(rect q, const row *r, int on) {
    const lobby_info *s = r->seen;
    const int h = ui_hover(q), there = s && s->state == LOBBY_THERE;
    ui_box(q, on ? RGBA(226, 142, 58, 20) : RGBA(255, 255, 255, h ? 20 : 8), 2);
    if (on) ui_box((rect){ q.x, q.y, 3, q.h }, C_ACCENT, 0);
    const char *state = !s || s->state == LOBBY_ASKING ? "asking \u2026" : s->state == LOBBY_SILENT ? "no answer" : s->state == LOBBY_NO_NAME ? "name not found" : "";
    color c = s && s->state == LOBBY_NO_NAME ? C_BAD : C_DIM;
    if (there) {
        const int full = s->slots && s->players >= s->slots;
        if (r->entry && r->entry->has_key && memcmp(r->entry->key, s->key, 32)) { state = "another key!"; c = C_BAD; }
        else if (!s->same_version) { state = "other version"; c = C_ACCENT; }
        else if (!s->same_content) { state = "other game files"; c = C_ACCENT; }
        else if (full) { state = "full"; c = C_ACCENT; }
        ui_textf(q.x + q.w - 16, q.y + 20, 17, ping_color((int)s->ping_ms), RIGHT, s->ping_ms < 1 ? "< 1 ms" : "%.0f ms", (double)s->ping_ms);
        ui_textf(q.x + q.w - 104, q.y + 20, 17, full ? C_ACCENT : C_TEXT, RIGHT, "%d / %d", s->players, s->slots);
        if (s->password) padlock(q.x + q.w - 212, q.y + 20, C_DIM);
    }
    if (state[0]) ui_text(q.x + q.w - (there ? 228 : 16), q.y + 21, 16, c, RIGHT, state);
    const float text_w = q.w - 20 - (there ? 236 + (state[0] ? 130 : 0) : 150);
    const char *name = r->name[0] ? r->name : there && s->name[0] ? s->name : r->address;
    ui_fit(q.x + 20, q.y + 9, text_w, 20, there || !s || s->state == LOBBY_ASKING ? C_TEXT : fade(C_TEXT, 0.6f), name);
    char under[ADDRESS_TEXT + 64];
    snprintf(under, sizeof under, "%s", r->address);
    if (r->entry && r->entry->joined) {
        const double days = difftime(time(0), (time_t)r->entry->joined) / 86400;
        const size_t n = strlen(under);
        if (days < 1) snprintf(under + n, sizeof under - n, "   joined today"); else snprintf(under + n, sizeof under - n, days < 2 ? "   joined yesterday" : "   joined %.0f days ago", days);
    }
    ui_fit(q.x + 20, q.y + 35, text_w, 14, C_DIM, under);
}

static void join_page(rect r) {
    const float x = r.x + 40, w = r.w - 80;
    enum { ROW = 62, HEAD = 40 };
    /* Where to */
    server_address a;
    const char *why;
    char wanted[ADDRESS_TEXT] = "";
    float y = r.y + 88;
    const address_state st = address_parse(&a, address, PROTO_PORT, &why);
    if (st == ADDRESS_OK) address_text(&a, PROTO_PORT, wanted, sizeof wanted);
    const float fw = w - 300;
    if (field((rect){ x, y, fw, 44 }, address, sizeof address, F_ADDRESS, "Address of a server, such as example.org or 192.168.1.20:24642", st == ADDRESS_WRONG ? FIELD_WRONG : 0) && st == ADDRESS_OK) join(wanted, "");
    server_entry *known = wanted[0] ? book_find(&book, wanted) : 0;
    if (main_button((rect){ x + fw + 14, y, 120, 44 }, "Join", st == ADDRESS_OK)) join(wanted, "");
    if (ui_button((rect){ x + fw + 146, y, 154, 44 }, known && known->favourite ? "A favourite" : "Add favourite", st == ADDRESS_OK && !(known && known->favourite))) {
        server_entry *e = book_add(&book, wanted);
        if (e) { e->favourite = 1; snprintf(picked, sizeof picked, "%s", wanted); address[0] = 0; book_sort(&book); book_write(); } else ui_beep(2);
    }
    ui_text(x + 2, y + 50, 15, st == ADDRESS_WRONG ? C_BAD : C_DIM, LEFT, why[0] ? why : book_failed ? "Your list of servers can't be written; see the console." : "Without a port, 24642 is used.");
    y += 90;

    /* The list. Every shown server is asked how it is */
    static row rows[BOOK_SERVERS + 64]; static lobby_info lan[64];
    int favourites = 0, n = 0;
    for (int i = 0; i < book.server_count; i++) if (book.servers[i].favourite) rows[n++] = (row){ book.servers[i].address, book.servers[i].name, lobby_watch(book.servers[i].address), &book.servers[i] };
    favourites = n;
    int found = online_demo_now.on ? online_demo_lan(lan, 64) : lobby_lan(lan, 64);
    for (int i = 0; i < found; i++) {
        int twice = 0;
        for (int k = 0; k < favourites; k++) twice |= !strcmp(rows[k].address, lan[i].address) || (rows[k].seen && rows[k].seen->state == LOBBY_THERE && !memcmp(rows[k].seen->key, lan[i].key, 32));
        if (!twice) rows[n++] = (row){ lan[i].address, lan[i].name, &lan[i], book_find(&book, lan[i].address) };
    }
    const rect view = { x, y, w, r.y + r.h - 84 - y };
    const float full = (float)n * (ROW + 6) + 2 * HEAD + 18 + (favourites ? 0 : 40) + (n > favourites ? 0 : 56);
    const row *chosen = 0;
    int at = -1;
    float ry = ui_scroll(view, &list_scroll, full);
    static float clicked; static char clicked_on[ADDRESS_TEXT];
    for (int i = 0; i <= n; i++) {
        if (i == 0) { section(x, ry, w - 14, "FAVOURITES", ""); ry += HEAD; if (!favourites) { ui_text(x + 2, ry, 16, C_DIM, LEFT, "None yet. Type an address above and press \u201cAdd favourite\u201d, or pick a server from your network."); ry += 40; } }
        if (i == favourites) {
            ry += 18;
            section(x, ry, w - 14, "IN YOUR NETWORK", n > favourites ? "" : "looking \u2026");
            ry += HEAD;
            if (n == favourites) ui_wrap(x + 2, ry, w - 40, 16, C_DIM, "Servers in the same home network appear here by themselves, if they use port 24642. Any other needs its address.");
        }
        if (i == n) break;
        const rect q = { x, ry, w - 14, ROW };
        const int on = !strcmp(picked, rows[i].address);
        if (ry + ROW > view.y && ry < view.y + view.h) row_draw(q, &rows[i], on);
        if (on) { chosen = &rows[i]; at = i; }
        if (ui_click(q)) {
            const int again = !strcmp(clicked_on, rows[i].address) && ui.now - clicked < 0.4f;
            snprintf(picked, sizeof picked, "%s", rows[i].address);
            snprintf(clicked_on, sizeof clicked_on, "%s", rows[i].address);
            clicked = ui.now;
            focus = F_NONE;
            if (again) join(rows[i].address, rows[i].name); else ui_beep(1);
        }
        ry += ROW + 6;
    }
    ui_scroll_end();
    if (!dialog && n && !g.console) {
        const int step = ui_key_typed(K_DOWN) - ui_key_typed(K_UP);
        if (step) {
            at = at < 0 ? step > 0 ? 0 : n - 1 : clampi(at + step, 0, n - 1);
            snprintf(picked, sizeof picked, "%s", rows[at].address);
            const float top = (float)at * (ROW + 6) + HEAD + (at >= favourites ? HEAD + 18 : 0) + (favourites ? 0 : 40);
            list_scroll = clampf(list_scroll, top + ROW - view.h, top);
            ui_beep(0);
        }
        if (chosen && focus == F_NONE && (ui_key(K_ENTER) || ui_key(K_KP_ENTER))) join(chosen->address, chosen->name);
    }

    /* What to do with the picked one */
    const float by = r.y + r.h - 64;
    if (chosen) {
        const int kept = chosen->entry && chosen->entry->favourite;
        if (main_button((rect){ x, by, 160, 42 }, "Join", 1)) join(chosen->address, chosen->name);
        else if (!kept && ui_button((rect){ x + 172, by, 160, 42 }, "Add favourite", 1)) {
            char name[SERVER_NAME], where[ADDRESS_TEXT];
            snprintf(name, sizeof name, "%s", chosen->name); snprintf(where, sizeof where, "%s", chosen->address);
            server_entry *e = book_add(&book, where);
            if (e) { e->favourite = 1; if (!e->name[0]) snprintf(e->name, sizeof e->name, "%s", name); book_sort(&book); book_write(); } else ui_beep(2);
        } else if (kept) {
            if (ui_button((rect){ x + 172, by, 130, 42 }, "Rename", 1)) { snprintf(renamed, sizeof renamed, "%s", chosen->name); dialog = DLG_RENAME; focus = F_DIALOG; }
            if (ui_button((rect){ x + 314, by, 130, 42 }, "Remove", 1) || (focus == F_NONE && !dialog && ui_key(K_DELETE))) { dialog = DLG_REMOVE; focus = F_NONE; }
        }
    }
}

/* --- the page: host --- */

static char host_password[PASSWORD_SIZE], host_port[8], host_seed[24], host_save[64];
static world_map host_map = MAP_DRY;
static save_info saves[64]; static int save_count = -1; static float save_scroll;

int online_save_is(const char *name) {
    const char *p = 0;
    for (const char *q = name; (q = strstr(q, " online")); q++) p = q;
    if (!p) return 0;
    p += 7;
    return !*p || (*p == ' ' && p[1] && strspn(p + 1, "0123456789") == strlen(p + 1));
}
void online_host_save(const char *name) {
    online_open();
    g.win = WIN_ONLINE;
    page = 1; focus = F_NONE; save_count = -1;
    snprintf(host_save, sizeof host_save, "%s", name);
}

/* A shared world gets a file of its own, so that the game it began as stays as it was */
static void save_name_for(const char *from, char *out, size_t size) {
    char base[44], path[640];
    text_clean(base, sizeof base, from);
    for (char *p = base; *p; p++) if (*p == '/' || *p == '.') *p = '_';
    for (int i = 1; i < 1000; i++) {
        if (i == 1) snprintf(out, size, "%s online", base); else snprintf(out, size, "%s online %d", base, i);
        FILE *f = game_save_path(path, sizeof path, out) ? 0 : fopen(path, "rb");
        if (!f) return;
        fclose(f);
    }
}

static void host_page(rect r) {
    const float x = r.x + 40, w = r.w - 80, lw = w * 0.44f, rx = x + lw + 44, rw = w - lw - 44, top = r.y + 92;
    const int low = r.h < 760;
    if (save_count < 0) {
        save_count = saves_list(saves, 64);
        int there = 0;
        for (int i = 0; i < save_count; i++) there |= !strcmp(saves[i].name, host_save);
        if (!there) host_save[0] = 0;
        if (!host_port[0]) snprintf(host_port, sizeof host_port, "%d", book.host.port);
    }
    server_address probe;
    char with_port[24];
    const char *port_why;
    snprintf(with_port, sizeof with_port, "x:%s", host_port);
    const address_state port_ok = address_parse(&probe, with_port, PROTO_PORT, &port_why);
    char text[320];
    snprintf(text, sizeof text, "In your home network others find this game by themselves. For friends elsewhere your router has to forward UDP port %d to this computer. The game doesn't open it for you; the router's manual calls it port forwarding.", port_ok == ADDRESS_OK ? probe.port : PROTO_PORT);
    const float foot = r.y + r.h - 64, note = foot - 40 - ui_wrap(0, 0, w - 40, low ? 15 : 17, 0, text);

    section(x, top, lw, "WORLD", "");
    const rect fresh = { x, top + 38, lw, 86 };
    const int is_new = !host_save[0];
    ui_box(fresh, is_new ? RGBA(226, 142, 58, 20) : RGBA(255, 255, 255, ui_hover(fresh) ? 20 : 8), 2);
    if (is_new) ui_box((rect){ x, fresh.y, 3, fresh.h }, C_ACCENT, 0);
    ui_text(x + 20, fresh.y + 9, 19, C_TEXT, LEFT, "A new world");
    ui_text(x + 20, fresh.y + 49, 16, C_DIM, LEFT, "Seed");
    if (ui_click(fresh)) { host_save[0] = 0; ui_beep(1); }
    static const world_map maps[MAP_COUNT] = { MAP_DRY, MAP_REGION };
    static const char *const tabs[MAP_COUNT] = { "DRY BASIN", "FIVE LANDS" };
    for (int i = 0; i < MAP_COUNT; i++) if (ui_tab((rect){ x + lw - 276 + (float)i * 132, fresh.y + 4, 128, 32 }, tabs[i], is_new && host_map == maps[i])) host_map = maps[i];
    (void)field((rect){ x + 72, fresh.y + 42, lw - 92, 34 }, host_seed, sizeof host_seed, F_HOST_SEED, "random", 0);
    const rect view = { x, fresh.y + 94, lw, note - 14 - fresh.y - 94 };
    float y = ui_scroll(view, &save_scroll, (float)save_count * 60);
    for (int i = 0; i < save_count; i++, y += 60) {
        const rect q = { x, y, lw - 14, 54 };
        const int on = !strcmp(host_save, saves[i].name), h = ui_hover(q);
        ui_box(q, on ? RGBA(226, 142, 58, 20) : RGBA(255, 255, 255, h ? 20 : 8), 2);
        if (on) ui_box((rect){ x, y, 3, 54 }, C_ACCENT, 0);
        ui_fit(x + 20, y + 6, lw - 50, 18, C_TEXT, saves[i].name);
        ui_textf(x + 20, y + 30, 14, C_DIM, LEFT, online_save_is(saves[i].name) ? "Day %d, %s, shared before" : "Day %d, %s", day_index(saves[i].time) + 1, map_names[saves[i].map]);
        if (h && ui.pressed & 1) { snprintf(host_save, sizeof host_save, "%.63s", saves[i].name); ui_beep(1); }
    }
    ui_scroll_end();
    if (!save_count) ui_text(x + 2, view.y + 8, 16, C_DIM, LEFT, "Your saved games would be listed here.");

    section(rx, top, rw, "SERVER", "");
    const float step = low ? 46 : 52, fx = rx + 118, fw = rw - 118;
    y = top + 40;
    #define LABEL(text) ui_text(rx, y + 9, 17, C_TEXT, LEFT, text)
    LABEL("Name");
    char suggestion[SERVER_NAME];
    snprintf(suggestion, sizeof suggestion, "%s's world", online_player_name());
    const int had = (int)hash_str(book.host.name);
    (void)field((rect){ fx, y, fw, 38 }, book.host.name, sizeof book.host.name, F_HOST_NAME, suggestion, 0);
    book_dirty |= had != (int)hash_str(book.host.name);
    y += step;
    LABEL("Password");
    (void)field((rect){ fx, y, fw, 38 }, host_password, sizeof host_password, F_HOST_PASSWORD, "none: everybody can join", FIELD_MASKED);
    y += step;
    LABEL("Port");
    (void)field((rect){ fx, y, 110, 38 }, host_port, sizeof host_port, F_HOST_PORT, "24642", port_ok != ADDRESS_OK ? FIELD_WRONG : 0);
    if (port_ok != ADDRESS_OK) ui_fit(fx + 124, y + 10, fw - 124, 15, C_BAD, "A number from 1 to 65535");
    else if (probe.port != PROTO_PORT) ui_fit(fx + 124, y + 10, fw - 124, 15, C_DIM, "Others have to type it: address:port");
    y += step;
    LABEL("Players");
    float slots = (float)book.host.slots;
    if (ui_slider((rect){ fx + 7, y, fw - 80, 38 }, &slots, 2, 128)) { book.host.slots = (int)roundf(slots); book_dirty = 1; }
    ui_textf(rx + rw, y + 8, 18, C_TEXT, RIGHT, "%d", book.host.slots);
    y += step - 12;
    const float upload = (float)book.host.slots * 0.2f;
    ui_textf(fx, y, 14, book.host.slots > 32 ? C_ACCENT : C_DIM, LEFT, book.host.slots > 32 ? "Full, that needs about %.0f Mbit/s of upload and a strong computer" : "Full, that needs about %.1f Mbit/s of upload", (double)upload);
    y += 30;
    book_dirty |= ui_check((rect){ rx, y, rw, 30 }, "Players can hurt each other", &book.host.pvp);
    y += 34;
    book_dirty |= ui_check((rect){ rx, y, rw, 30 }, "Players can damage what others built", &book.host.raze);
    #undef LABEL

    ui_box((rect){ x, note, w, foot - 12 - note }, RGBA(226, 142, 58, 12), 2);
    ui_box((rect){ x, note, 3, foot - 12 - note }, C_ACCENT, 0);
    ui_wrap(x + 20, note + 13, w - 40, low ? 15 : 17, RGBA(222, 206, 180, 255), text);

    if (main_button((rect){ x, foot, 220, 42 }, "Open the game", port_ok == ADDRESS_OK)) {
        static char path[640], name[SERVER_NAME];
        char *end;
        u64 seed = strtoull(host_seed, &end, 10);
        if (!host_seed[0]) seed = eng_time_ns() / 1000 % 1000000007ull; else if (*end) seed = hash_str(host_seed);
        snprintf(name, sizeof name, "%s", book.host.name[0] ? book.host.name : suggestion);
        if (is_new) save_name_for(name, g.save_name, sizeof g.save_name);
        else if (online_save_is(host_save)) snprintf(g.save_name, sizeof g.save_name, "%s", host_save);
        else save_name_for(host_save, g.save_name, sizeof g.save_name);
        book.host.port = probe.port;
        book_write();
        trying.active = 0; trying.address[0] = 0; focus = F_NONE; save_count = -1;
        snprintf(trying.name, sizeof trying.name, "%s", name);
        const online_options o = { .host = 1, .port = probe.port, .seed = seed, .map = host_map, .name = online_player_name(), .server_name = name, .password = host_password, .slots = book.host.slots,
            .pvp = book.host.pvp, .raze = book.host.raze, .save = is_new || game_save_path(path, sizeof path, host_save) ? 0 : path };
        game_online(&o);
        return;
    }
    if (!is_new && !online_save_is(host_save)) ui_fit(x + 236, foot + 12, w - 236 - 180, 15, C_DIM, "Your own save stays as it is, the shared world gets a new one.");
}

/* --- dialogs --- */

static rect dialog_box(float w, float h, color c, const char *title) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(4, 5, 7, 170), 0);
    w = minf(w, ui.w - 60);
    const rect r = { (ui.w - w) * 0.5f, maxf((ui.h - h) * 0.42f, 20), w, h };
    ui_box(r, RGBA(14, 16, 18, 255), 2);
    ui_panel(r);
    ui_box((rect){ r.x, r.y, r.w, 3 }, c, 0);
    float size = 36;                                   /* a long title gets smaller instead of leaving the box */
    while (size > 22 && ui_head(0, -500, size, 0.03f, 0, LEFT, title) > w - 72) size -= 2;
    ui_head(r.x + 36, r.y + 24, size, 0.03f, c == C_BAD ? c : C_TEXT, LEFT, title);
    return r;
}

static void password_dialog(void) {
    const rect r = dialog_box(620, 316, C_ACCENT, trying.wrong ? "WRONG PASSWORD" : "THIS SERVER HAS A PASSWORD");
    const float x = r.x + 36, w = r.w - 72;
    ui_fit(x, r.y + 78, w, 17, C_DIM, trying.name);
    if (trying.wrong) ui_text(x, r.y + 104, 16, C_BAD, LEFT, "The server didn't accept it. Capital and small letters count.");
    const int enter = field((rect){ x, r.y + 132, w, 44 }, trying.password, sizeof trying.password, F_DIALOG, "Password", FIELD_MASKED);
    ui_check((rect){ x, r.y + 186, w, 30 }, "Keep it on this computer, readable for whoever can read your files", &trying.keep);
    const int go = main_button((rect){ x, r.y + r.h - 66, 160, 42 }, "Join", trying.password[0] != 0);
    if (ui_button((rect){ r.x + r.w - 36 - 160, r.y + r.h - 66, 160, 42 }, "Cancel", 1)) { dialog = DLG_NONE; focus = F_NONE; forget_password(); return; }
    if ((go || enter) && trying.password[0]) go_in();
    else if (enter) focus = F_DIALOG;
}

static void key_dialog(void) {
    static const char what[] = "Every server proves who it is with a key. Last time the one at this address had another. Either its owner set it up anew, or somebody is pretending to be that server to get your password. "
        "Ask the owner, not over this server, to read you the new fingerprint. Join only if every group matches.";
    lobby_frame(0);
    const lobby_info *seen = trying.address[0] && !online_demo_now.on ? lobby_watch(trying.address) : 0;
    if (seen && seen->state == LOBBY_THERE && memcmp(seen->key, change.old_key, 32) && (!change.known || memcmp(seen->key, change.new_key, 32))) {
        memcpy(change.new_key, seen->key, 32);
        change.known = 1; change.sure = 0;           /* whatever was confirmed, it was not this one */
    }
    const float want = minf(860, ui.w - 60), text_h = ui_wrap(0, 0, want - 72, 17, 0, what);
    const rect r = dialog_box(want, text_h + 414, C_BAD, "THIS IS NOT THE SERVER YOU KNOW");
    const float x = r.x + 36, w = r.w - 72;
    ui_fit(x, r.y + 76, w, 18, C_TEXT, trying.name);
    ui_wrap(x, r.y + 108, w, 17, RGBA(222, 206, 190, 255), what);
    float y = r.y + 122 + text_h;
    for (int i = 0; i < 2; i++, y += 74) {
        char a[40], b[40];
        ui_box((rect){ x, y, w, 66 }, i ? RGBA(212, 82, 62, 34) : RGBA(255, 255, 255, 10), 2);
        ui_text(x + 16, y + 21, 17, i ? C_BAD : C_DIM, LEFT, i ? "Now" : "Until now");
        if (i && !change.known) { ui_text(x + 130, y + 21, 17, C_DIM, LEFT, "asking the server for it \u2026"); continue; }
        fingerprint(i ? change.new_key : change.old_key, a, b);
        ui_mono(x + 130, y + 9, 18, i ? C_TEXT : C_DIM, a);
        ui_mono(x + 130, y + 34, 18, i ? C_TEXT : C_DIM, b);
    }
    ui_check((rect){ x, y + 8, w, 30 }, "The owner has read the new fingerprint to me, and it matches", &change.sure);
    if (!change.known) change.sure = 0;
    /* The safe way out is the bright one; no key on the keyboard leads in */
    if (main_button((rect){ x, r.y + r.h - 66, 200, 42 }, "Don't join", 1)) { dialog = DLG_NONE; forget_password(); return; }
    if (ui_button((rect){ r.x + r.w - 36 - 280, r.y + r.h - 66, 280, 42 }, "Trust the new key", change.sure)) {
        server_entry *e = book_find(&book, trying.address);
        if (!e) { dialog = DLG_NONE; return; }
        memcpy(e->key, change.new_key, 32);
        book_write();
        char where[ADDRESS_TEXT], name[SERVER_NAME];
        snprintf(where, sizeof where, "%s", trying.address); snprintf(name, sizeof name, "%s", trying.name);
        dialog = DLG_NONE;
        join(where, name);
    }
}

static void fail_dialog(void) {
    const failure f = failure_of(failed.reason, failed.playing);
    const int local = failed.reason == FAIL_LOCAL;
    char said[220] = "";
    if (failed.said[0]) snprintf(said, sizeof said, local ? "%s" : "The server says: \u201c%s\u201d", failed.said);
    const float w = 600 - 72, h1 = ui_wrap(0, 0, w, 19, 0, local && said[0] ? said : f.what), h2 = !local && said[0] ? ui_wrap(0, 0, w, 16, 0, said) + 12 : 0, h3 = f.todo[0] ? ui_wrap(0, 0, w, 17, 0, f.todo) : 0;
    const rect r = dialog_box(600, 80 + 14 + h1 + 12 + h2 + h3 + 24 + 66, failed.reason == NET_BANNED ? C_BAD : C_ACCENT, f.title);
    const float x = r.x + 36;
    float y = r.y + 82;
    y += ui_wrap(x, y, w, 19, C_TEXT, local && said[0] ? said : f.what) + 12;
    if (h2 > 0) y += ui_wrap(x, y, w, 16, C_ACCENT, said) + 12;
    ui_wrap(x, y, w, 17, C_DIM, f.todo);
    const int again = trying.address[0] && !local && failed.reason != NET_BANNED && failed.reason != NET_CONTENT && failed.reason != NET_VERSION && page == 0;
    const float by = r.y + r.h - 62;
    if (again && ui_button((rect){ x, by, 180, 42 }, "Try again", 1)) { char password[PASSWORD_SIZE]; memcpy(password, trying.password, sizeof password); const int keep = trying.keep; char where[ADDRESS_TEXT], name[SERVER_NAME];
        snprintf(where, sizeof where, "%s", trying.address); snprintf(name, sizeof name, "%s", trying.name);
        if (password[0]) { memcpy(trying.password, password, sizeof password); trying.keep = keep; go_in(); } else join(where, name);
        sec_wipe(password, sizeof password);
        return; }
    if (main_button((rect){ r.x + r.w - 36 - 160, by, 160, 42 }, "Close", 1) || (!g.console && (ui_key(K_ENTER) || ui_key(K_KP_ENTER)))) { dialog = DLG_NONE; forget_password(); }
}

static void entry_dialog(void) {
    server_entry *e = book_find(&book, picked);
    if (!e) { dialog = DLG_NONE; return; }
    const int rename = dialog == DLG_RENAME;
    const rect r = dialog_box(560, 256, C_ACCENT, rename ? "RENAME" : "REMOVE THIS FAVOURITE?");
    const float x = r.x + 36, w = r.w - 72, by = r.y + r.h - 66;
    int yes = 0;
    if (rename) { ui_fit(x, r.y + 78, w, 16, C_DIM, e->address); yes = field((rect){ x, r.y + 110, w, 44 }, renamed, sizeof renamed, F_DIALOG, "What you call it; empty: its own name", 0); }
    else { ui_fit(x, r.y + 82, w, 20, C_TEXT, e->name[0] ? e->name : e->address); ui_wrap(x, r.y + 114, w, 16, C_DIM, "A kept password is deleted. The server's key stays remembered, so that you are warned if somebody else answers there."); }
    if (main_button((rect){ x, by, 160, 42 }, rename ? "Rename" : "Remove", 1)) yes = 1;
    if (ui_button((rect){ r.x + r.w - 196, by, 160, 42 }, "Cancel", 1)) { dialog = DLG_NONE; focus = F_NONE; return; }
    if (!yes) return;
    if (rename) text_clean(e->name, sizeof e->name, renamed);
    else { e->favourite = 0; sec_wipe(e->password, sizeof e->password); if (!e->has_key) book_remove(&book, e); picked[0] = 0; }
    book_write();
    dialog = DLG_NONE; focus = F_NONE;
}

static int same_person(void) {
    const online_person *p = &online_now.people[asked.slot];
    return asked.slot < MAX_PLAYERS && p->here && p->id == asked.id && !strcmp(p->name, asked.name);
}
static void person_dialog(void) {
    const int ban = dialog == DLG_BAN;
    if (!same_person()) { dialog = DLG_NONE; return; }                 /* gone meanwhile; somebody else may have the place */
    const rect r = dialog_box(560, 256, ban ? C_BAD : C_ACCENT, ban ? "BAN THIS PLAYER?" : "SEND THIS PLAYER OUT?");
    const float x = r.x + 36, w = r.w - 72, by = r.y + r.h - 66;
    ui_fit(x, r.y + 82, w, 22, C_TEXT, asked.name);
    ui_wrap(x, r.y + 116, w, 16, C_DIM, ban ? "They have to leave and can't come back until you lift the ban, under this name or another." : "They have to leave, but can join again at once.");
    if (main_button((rect){ x, by, 160, 42 }, ban ? "Ban" : "Send out", 1)) {
        const int bad = ban ? online_ban_player(asked.slot) : online_kick(asked.slot, "");
        if (bad) ui_beep(2);
        dialog = DLG_NONE;
        return;
    }
    if (ui_button((rect){ r.x + r.w - 196, by, 160, 42 }, "Cancel", 1)) dialog = DLG_NONE;
}

static void dialogs_draw(void) {
    switch (dialog) {
    case DLG_PASSWORD: password_dialog(); break;
    case DLG_KEY: key_dialog(); break;
    case DLG_FAIL: fail_dialog(); break;
    case DLG_RENAME: case DLG_REMOVE: entry_dialog(); break;
    case DLG_KICK: case DLG_BAN: person_dialog(); break;
    case DLG_NONE: break;
    }
}
static void dialogs(void) {
    const dialog_id now = dialog;
    dialogs_draw();
    dialog_drawn = now;
}
int online_escape(void) {
    if (g.mode == MODE_TITLE && g.win != WIN_ONLINE) return 0;
    if (dialog) { if (dialog == DLG_PASSWORD || dialog == DLG_KEY || dialog == DLG_FAIL) forget_password(); dialog = DLG_NONE; focus = F_NONE; return 1; }
    if (focus == F_CHAT) { focus = F_NONE; return 1; }
    return 0;
}

void online_page(rect r) {
    if (!book_open && !book_failed) {                    /* came here straight from --connect: what went wrong stays on the screen */
        const dialog_id shown = dialog;
        online_open();
        if (shown) { dialog = shown; focus = F_NONE; }
    }
    if (dialog) ui_modal(0);                         /* the page lies below and rests */
    const float x = r.x + 40, w = r.w - 80;
    static const char *const tabs[] = { "JOIN", "HOST A GAME" };
    for (int i = 0; i < 2; i++) if (ui_tab((rect){ x + (float)i * 150, r.y + 24, 146, 42 }, tabs[i], page == i)) { page = i; focus = F_NONE; save_count = -1; }
    if (session_name[0]) ui_textf(x + w, r.y + 34, 17, C_DIM, RIGHT, "You are %s", session_name);
    else {
        const u32 before = hash_str(book.me);
        ui_text(x + w - 252, r.y + 35, 17, C_DIM, RIGHT, "Your name");
        (void)field((rect){ x + w - 240, r.y + 27, 240, 38 }, book.me, sizeof book.me, F_ME, "Survivor", 0);
        book_dirty |= before != hash_str(book.me);
    }
    if (book_dirty && focus == F_NONE && !(ui.down & 1)) book_write();
    static const field_id joins[] = { F_ADDRESS, F_ME }, hosts[] = { F_HOST_SEED, F_HOST_NAME, F_HOST_PASSWORD, F_HOST_PORT, F_ME };
    if (page) tab_order(hosts, COUNT(hosts)); else tab_order(joins, COUNT(joins));
    lobby_frame(page == 0);
    if (page) host_page(r); else join_page(r);
    if (g.mode != MODE_TITLE) return;                /* joining has begun */
    if (ui_button((rect){ r.x + r.w - 200, r.y + r.h - 64, 160, 42 }, "Back", 1)) { if (book_dirty) book_write(); g.win = WIN_NONE; }
    dialogs();
}

/* --- on the way in --- */

void online_loading(void) {
    static float began; static online_stage last; static int was = -1;
    const online_stage now = online_stage_now();
    const int hosting = online_hosting();
    static const char *const joins[] = { "Knocking at the server", "Making its world", "Walking in" }, *const hosts[] = { "Making the world", "Opening the door", "Walking in" };
    const int step = now == ONLINE_STOPPING ? last == ONLINE_STOPPING ? 0 : (int)last : hosting ? now == ONLINE_WORLD ? 0 : now == ONLINE_KNOCK ? 1 : 2 : (int)now;
    if (was != step) { if (was > step || was < 0 || g.time - began > 60) began = g.time; if (was < 0 || step != was) began = g.time; was = step; }
    if (now != ONLINE_STOPPING) last = now;
    const float waited = g.time - began;
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(5, 7, 9, 150), 0);
    menu_back_drop(1);
    const float x = 116, bottom = ui.h - 150;
    float y = bottom - 316;
    ui_head(x - 2, y, 62, 0.04f, C_TEXT, LEFT, now == ONLINE_STOPPING ? "STOPPING" : hosting ? "OPENING YOUR GAME" : "JOINING");
    ui_fit(x, y + 82, ui.w - 2 * x, 21, RGBA(214, 190, 156, 255), trying.active || (hosting && trying.name[0]) ? trying.name : hosting ? g.save_name : "");
    y += 136;
    for (int i = 0; i < 3; i++, y += 40) {
        const int done = i < step, on = i == step;
        const float cy = y + 12;
        ui_border((rect){ x, cy - 10, 20, 20 }, done || on ? C_ACCENT : C_LINE, 10, 2);
        if (done) ui_box((rect){ x + 5, cy - 5, 10, 10 }, C_ACCENT, 5);
        if (on) { const float t = fmodf(g.time * 0.8f, 1); ui_arc(x + 10, cy, 10, 3, t, t + 0.25f, RGBA(255, 226, 190, 255)); }
        const float tw = ui_text(x + 36, y, 20, done ? C_DIM : on ? C_TEXT : fade(C_DIM, 0.6f), LEFT, (hosting ? hosts : joins)[i]);
        if (on && waited > 2) ui_textf(x + 36 + tw + 14, y + 3, 16, C_DIM, LEFT, now == ONLINE_KNOCK && !hosting ? "%.0f s, no answer yet" : "%.0f s", (double)waited);
    }
    ui_box((rect){ x, bottom - 40, ui.w - 2 * x, 2 }, RGBA(255, 255, 255, 34), 0);
    ui_box((rect){ x, bottom - 41, (ui.w - 2 * x) * ((float)step + 1 - expf(-waited / 2.5f)) / 3, 4 }, C_ACCENT, 0);
    if (now == ONLINE_STOPPING) ui_text(x, bottom + 12, 17, C_DIM, LEFT, "The half-made world has to be put away first \u2026");
    else if (ui_button((rect){ x, bottom, 200, 46 }, "Cancel", 1)) online_cancel();
    ui_modal(0);
}

/* --- chat --- */

static chat_log talk; static chat_rate rate; static char line[CHAT_TEXT]; static int to_crew, talk_fresh, just_opened; static float talk_scroll, hushed_until; static float list_shown, tab_at = -1;
enum { TALK_WIDE = 480, TALK_SECONDS = 14 };

static talkers speaking; static_assert(COUNT(speaking.until) == MAX_PLAYERS);
float online_talks(u32 who) { return online_now.on ? talk_left(&speaking, who, g.time) : 0; }
int online_chatting(void) { return focus == F_CHAT && online_now.on && g.mode == MODE_GAME; }
void online_hushed(float seconds) { hushed_until = maxf(hushed_until, g.time + seconds); }
void online_heard(talk_kind kind, u32 who, const char *text) {
    const online_person *p = who < MAX_PLAYERS ? &online_now.people[who] : 0;
    if (kind != TALK_NEWS && !p) return;
    if (!chat_hear(&talk, &speaking, &book, kind, who, p ? p->id : 0, p ? p->name : "", text, p && who == g.me, g.time)) return;
    talk_fresh = 1;
    if (kind != TALK_NEWS && who != g.me) audio_play(audio_sound("message"), BUS_UI, 0.25f, 1.15f);
}

/* One message: who in colour, then what was said, going on below it. c alpha 0 only measures */
static float talk_line(const chat_line *l, float x, float y, float w, float a) {
    const float size = 17;
    float used = 0;
    if (l->kind != TALK_NEWS) {
        char who[PLAYER_NAME + 16];
        snprintf(who, sizeof who, l->kind == TALK_CREW ? "%s (crew):" : "%s:", l->name);
        const color c = l->kind == TALK_CREW ? C_CREW : l->mine ? C_ACCENT : RGBA(214, 190, 156, 255);
        used = ui_text(x, y, size, fade(c, a), LEFT, who) + 7;
    }
    return ui_wrap_from(x, y, used, w, size, fade(l->kind == TALK_NEWS ? C_DIM : C_TEXT, a), l->text);
}

static int in_crew(void) { return online_now.people[g.me].crew != 0; }

static void talk_draw(void) {
    const float x = 34, top = 92, w = TALK_WIDE;
    if (!online_chatting()) {
        /* The last few, each for a while */
        int n = 0;
        float high = 0;
        for (const chat_line *l; n < 7 && (l = chat_back(&talk, (u32)n)) && g.time - l->time < TALK_SECONDS; n++) {
            const float h = talk_line(l, 0, -900, w - 20, 0) + 6;
            if (n && high + h > ui.h * 0.42f - top) break;
            high += h;
        }
        for (float y = top; n > 0; n--) {
            const chat_line *l = chat_back(&talk, (u32)n - 1);
            const float a = clampf((TALK_SECONDS - (g.time - l->time)) / 2, 0, 1), h = talk_line(l, 0, -900, w - 20, 0);
            ui_box((rect){ x, y, w, h + 3 }, RGBA(12, 14, 15, (u32)(150 * a)), 3);
            talk_line(l, x + 10, y + 1, w - 20, a);
            y += h + 6;
        }
        return;
    }
    ui_modal(1);
    const float h = clampf(ui.h * 0.5f, 300, 520);
    const rect r = { x - 10, top - 10, w + 20, h };
    ui_panel(r);
    const rect view = { x, top, w, h - 84 };
    float full = 0;
    u32 n = 0;
    for (const chat_line *l; (l = chat_back(&talk, n)); n++) full += talk_line(l, 0, -900, w - 20, 0) + 4;
    const float most = maxf(full - view.h, 0);
    if (talk_fresh) { talk_scroll = most; talk_fresh = 0; }
    talk_scroll += (float)(ui_key_typed(K_PGDN) - ui_key_typed(K_PGUP)) * view.h * 0.8f;
    float y = ui_scroll(view, &talk_scroll, full);
    if (full < view.h) y += view.h - full;
    while (n--) {
        const chat_line *l = chat_back(&talk, n);
        const float lh = talk_line(l, 0, -900, w - 20, 0) + 4;
        if (y + lh > view.y && y < view.y + view.h) talk_line(l, x, y, w - 20, 1);
        y += lh;
    }
    ui_scroll_end();
    if (!talk.total) ui_text(x, top + view.h - 28, 16, C_DIM, LEFT, "Nobody has said anything yet.");
    if (!in_crew()) to_crew = 0;
    if (in_crew() && ui_key(K_TAB)) { to_crew = !to_crew; ui_beep(1); }
    const float fy = top + h - 76;
    if (ui_button((rect){ x, fy, 92, 36 }, to_crew ? "Crew" : "All", in_crew())) to_crew = !to_crew;
    const float wait = maxf(hushed_until - g.time, chat_rate_wait(&rate, g.time));
    const int enter = field((rect){ x + 100, fy, w - 100, 36 }, line, sizeof line, F_CHAT, to_crew ? "To your crew" : "To everybody on the server", 0);
    const int left = (int)sizeof line - 1 - (int)strlen(line);
    if (wait > 0) ui_textf(x + 100, fy + 39, 14, C_ACCENT, LEFT, "Not so fast: the next one in %.0f s", (double)ceilf(wait));
    else ui_text(x + 100, fy + 39, 14, C_DIM, LEFT, in_crew() ? "Enter sends, Tab changes who hears it, Esc closes" : "Enter sends, Esc closes");
    if (left < 40) ui_textf(x + w, fy + 39, 14, left ? C_DIM : C_BAD, RIGHT, "%d left", left);
    if (just_opened) { just_opened = 0; focus = F_CHAT; }          /* the Enter that opened it is not one that sends */
    else if (enter) {
        char out[CHAT_TEXT];
        if (!text_clean(out, sizeof out, line)) line[0] = 0;
        else if (wait > 0) { ui_beep(2); focus = F_CHAT; }
        else if (online_say(to_crew ? CHAT_CREW : CHAT_ALL, out)) { ui_beep(2); focus = F_CHAT; }
        else { (void)chat_rate_take(&rate, g.time); line[0] = 0; }
    }
    ui_modal(0);
}

/* --- who is here --- */

static int by_rank(const void *a, const void *b) {
    const online_person *p = &online_now.people[*(const u8 *)a], *q = &online_now.people[*(const u8 *)b], *m = &online_now.people[g.me];
    const int x = p == m ? 0 : p->crew && p->crew == m->crew ? 1 : 2, y = q == m ? 0 : q->crew && q->crew == m->crew ? 1 : 2;
    if (x != y) return x - y;
    const int n = strcasecmp(p->name, q->name);
    return n ? n : p < q ? -1 : 1;
}
static int ranked(u8 out[MAX_PLAYERS]) {
    int n = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) if (online_now.people[i].here) out[n++] = (u8)i;
    qsort(out, (size_t)n, 1, by_rank);
    return n;
}
static const char *name_of(u32 who) { return who == g.me && !online_now.people[who].name[0] ? online_player_name() : online_now.people[who].name; }
static color person_color(u32 who) { const online_person *p = &online_now.people[who]; return who == g.me ? C_ACCENT : p->crew && p->crew == online_now.people[g.me].crew ? C_CREW : C_TEXT; }

static void who_draw(void) {
    u8 order[MAX_PLAYERS];
    const int n = ranked(order);
    int crews = 0, pings = 0;
    for (int i = 0; i < n; i++) { crews |= online_now.people[order[i]].crew; pings |= online_now.people[order[i]].ping_ms; }
    const float a = list_shown, line_h = 25, most_w = ui.w - 120;
    const int rows = maxi((int)((ui.h - 330) / line_h), 4);
    int cols = clampi((n + rows - 1) / rows, 1, maxi((int)(most_w / 320), 1));
    const int lines = mini((n + cols - 1) / cols, rows), shown = lines * cols;
    const float cw = cols == 1 ? 620 : minf((most_w - 60) / (float)cols, 440), w = cw * (float)cols + 60, h = (float)lines * line_h + (n > shown || n == 1 ? 126 : 100);
    const rect r = { (ui.w - w) * 0.5f, maxf((ui.h - 90 - h) * 0.45f, 96), w, h };
    static int first;
    if (n <= shown) first = 0;
    else { static float roll; roll += ui.in->wheel; if (fabsf(roll) >= 9) { first = clampi(first + (roll > 0 ? lines : -lines), 0, (n - shown + lines - 1) / lines * lines); roll = 0; } }
    ui_box(r, RGBA(10, 12, 13, (u32)(242 * a)), 2);
    ui_across((rect){ r.x, r.y, r.w * 0.6f, 2 }, fade(C_ACCENT, 0.9f * a), fade(C_ACCENT, 0));
    char count[48];
    if (online_now.slots) snprintf(count, sizeof count, "%d of %d players", n, online_now.slots); else snprintf(count, sizeof count, n == 1 ? "%d player" : "%d players", n);
    ui_text(r.x + w - 30, r.y + 24, 17, fade(C_DIM, a), RIGHT, count);
    ui_fit(r.x + 30, r.y + 18, w - 90 - ui_width(count, 17), 24, fade(C_TEXT, a), online_server_name());
    for (int c = 0; c < cols; c++) {
        const float x = r.x + 30 + (float)c * cw, in = cw - (c + 1 < cols ? 28 : 0);
        const float ping_x = x + in, crew_x = x + in * 0.56f, y0 = r.y + 60;
        ui_text(x, y0, 13, fade(C_DIM, a * 0.8f), LEFT, "Name");
        if (crews) ui_text(crew_x, y0, 13, fade(C_DIM, a * 0.8f), LEFT, "Crew");
        if (pings) ui_text(ping_x, y0, 13, fade(C_DIM, a * 0.8f), RIGHT, "Ping");
        ui_box((rect){ x, y0 + 20, in, 1 }, RGBA(255, 255, 255, (u32)(36 * a)), 0);
        for (int i = 0; i < lines; i++) {
            const int at = first + c * lines + i;
            if (at >= n) break;
            const u32 who = order[at];
            const online_person *p = &online_now.people[who];
            const float y = y0 + 26 + (float)i * line_h, name_w = (crews ? crew_x : ping_x - 50) - x - 12;
            if (who == g.me) ui_box((rect){ x - 8, y - 2, in + 16, line_h - 1 }, fade(C_ACCENT, 0.06f * a), 2);
            const float used = ui_fit(x, y, name_w - (p->admin ? 42 : 0), 16, fade(person_color(who), a * (book_muted(&book, p->id, p->name) ? 0.45f : 1)), name_of(who));
            if (p->admin) badge(x + used + 7, y + 3, a);
            if (p->crew_name[0]) ui_fit(crew_x, y, ping_x - 50 - crew_x, 15, fade(p->crew == online_now.people[g.me].crew ? C_CREW : C_DIM, a), p->crew_name);
            if (p->ping_ms) ui_textf(ping_x, y, 15, fade(ping_color(p->ping_ms), a), RIGHT, "%u", p->ping_ms);
        }
    }
    if (n > shown) ui_textf(r.x + w * 0.5f, r.y + h - 30, 14, fade(C_DIM, a), CENTER, "%d to %d of %d, turn the wheel for the others", first + 1, mini(first + shown, n), n);
    else if (n == 1) ui_text(r.x + 30, r.y + h - 32, 15, fade(C_DIM, a), LEFT, "Nobody else is here.");
   
}

void online_players_page(rect r) {
    static float at; static int banned;
    const float x = r.x + 40, w = r.w - 80;
    if (!online_now.on) { g.win = WIN_PAUSE; return; }
    if (dialog) ui_modal(0);
    if (!online_now.can_ban) banned = 0;
    if (online_now.can_ban) { for (int i = 0; i < 2; i++) if (ui_tab((rect){ x + (float)i * 150, r.y + 24, 146, 42 }, i ? "BANNED" : "PLAYERS", banned == i)) { banned = i; at = 0; } }
    else ui_head(x, r.y + 24, 44, 0.03f, C_TEXT, LEFT, "PLAYERS");
    u8 order[MAX_PLAYERS];
    const int n = banned ? online_now.ban_count : ranked(order);
    if (!banned) { if (online_now.slots) ui_textf(x + w, r.y + 38, 17, C_DIM, RIGHT, "%d of %d", n, online_now.slots); else ui_textf(x + w, r.y + 38, 17, C_DIM, RIGHT, "%d", n); }
    enum { ROW = 48 };
    const rect view = { x, r.y + 92, w, r.h - 186 };
    float y = ui_scroll(view, &at, (float)n * ROW);
    for (int i = 0; i < n; i++, y += ROW) {
        if (y + ROW < view.y || y > view.y + view.h) continue;
        const rect q = { x, y, w - 14, ROW - 4 };
        ui_box(q, RGBA(255, 255, 255, ui_hover(q) ? 18 : i & 1 ? 8 : 4), 2);
        if (banned) {
            const online_ban *b = &online_now.bans[i];
            ui_fit(x + 16, y + 11, w - 200, 18, C_TEXT, b->name[0] ? b->name : "without a name");
            if (ui_button((rect){ x + w - 14 - 128, y + 6, 120, 32 }, "Lift the ban", 1) && online_unban(b->id)) ui_beep(2);
            continue;
        }
        const u32 who = order[i];
        const online_person *p = &online_now.people[who];
        const float right = x + w - 14, buttons = 3 * 90 + 8, middle = x + (w - buttons) * 0.5f;
        const float used = ui_fit(x + 16, y + 11, middle - x - 72, 18, person_color(who), name_of(who));
        if (p->admin) badge(x + 16 + used + 8, y + 16, 1);
        if (p->crew_name[0]) ui_fit(middle, y + 12, right - buttons - 80 - middle, 16, C_DIM, p->crew_name);
        if (p->ping_ms) ui_textf(right - buttons - 14, y + 12, 16, ping_color(p->ping_ms), RIGHT, "%u ms", p->ping_ms);
        if (who == g.me) { ui_text(right - 16, y + 12, 16, C_DIM, RIGHT, "you"); continue; }
        const int muted = book_muted(&book, p->id, p->name);
        float bx = right - 90 * (float)(1 + (online_now.can_kick != 0) + (online_now.can_ban != 0));
        if (ui_button((rect){ bx, y + 6, 84, 32 }, muted ? "Unmute" : "Mute", 1)) { book_mute(&book, p->id, p->name, !muted); book_write(); }
        if (p->admin && !online_now.hosting) continue;
        dialog_id ask = DLG_NONE;
        bx += 90;
        if (online_now.can_kick && ui_button((rect){ bx, y + 6, 84, 32 }, "Kick", 1)) ask = DLG_KICK;
        bx += 90 * (float)(online_now.can_kick != 0);
        if (online_now.can_ban && ui_button((rect){ bx, y + 6, 84, 32 }, "Ban", 1)) ask = DLG_BAN;
        if (ask) { dialog = ask; asked.slot = who; asked.id = p->id; snprintf(asked.name, sizeof asked.name, "%s", p->name); }
    }
    ui_scroll_end();
    if (banned && !n) ui_text(x + 2, view.y, 17, C_DIM, LEFT, "Nobody is banned.");
    if (!banned && n <= 1) ui_wrap(x + 2, view.y + 62, w - 40, 17, C_DIM, online_now.hosting ? "Nobody else is here yet. In your home network others find this game under Multiplayer; from elsewhere they need your internet address, and your router has to let the port through." : "Nobody else is here right now.");
    ui_fit(x, r.y + r.h - 52, w - 220, 15, C_DIM, banned ? "Bans hang on the player's key, not on the name." : "Muting is yours alone: you no longer see what they write.");
    if (ui_button((rect){ r.x + r.w - 200, r.y + r.h - 64, 160, 42 }, "Back", 1)) g.win = WIN_PAUSE;
    dialogs();
}

/* --- in the world --- */

static float tag_shown[MAX_PLAYERS]; static u8 tag_free[MAX_PLAYERS];

/* Names over the heads of those who can really be seen */
static void tags(const sim *s) {
    enum { MOST = 24 };
    static u32 turn;
    struct { u32 who; float d, x, y; } near[MOST];
    rect taken[MOST];
    int n = 0, used = 0;
    turn++;
    const vec3 ahead = look_dir(g.eye_yaw, g.eye_pitch), right = v3(cosf(g.eye_yaw), 0, -sinf(g.eye_yaw)), up = v3_cross(right, ahead);
    const float half = tanf(g.fov * PI_F / 360), zoom = tanf(set.fov * PI_F / 360) / half;     /* through a sight the far ones are near */
    const u32 mine = online_now.people[g.me].crew;
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        vec3 head;
        const online_person *p = &online_now.people[i];
        if (i == g.me || !p->here || !p->name[0] || !scene_person(i, &head)) { tag_shown[i] = 0; tag_free[i] = 0; continue; }
        const vec3 to = v3_sub(head, g.eye);
        const float d = v3_len(to), reach = (mine && p->crew == mine ? 90.0f : 34.0f) * minf(zoom, 4), z = v3_dot(to, ahead);
        if (d > reach || z < 0.3f) { tag_shown[i] = 0; tag_free[i] = 0; continue; }
        if ((i + turn) % 4 == 0 || tag_shown[i] <= 0) {
            ray_hit hit;
            tag_free[i] = d < 0.5f || !phys_raycast(s->phys, g.eye, v3_mul(to, 1 / d), d - 0.3f, BODY_SOLID, PHYS_NONE, &hit);
        }
        if (!tag_free[i] && tag_shown[i] < 0.02f) { tag_shown[i] = 0; continue; }
        const vec3 over = v3_add(to, v3(0, 0.32f, 0));
        const float oz = maxf(v3_dot(over, ahead), 0.1f);
        int at = n < MOST ? n++ : n;                        /* the nearest ones, near first */
        while (at > 0 && near[at - 1].d > d) { if (at < MOST) near[at] = near[at - 1]; at--; }
        if (at < MOST) { near[at].who = i; near[at].d = d; near[at].x = ui.w * 0.5f + v3_dot(over, right) / (oz * half) * ui.h * 0.5f; near[at].y = ui.h * 0.5f - v3_dot(over, up) / (oz * half) * ui.h * 0.5f; }
    }
    for (int i = 0; i < n; i++) {
        const u32 who = near[i].who;
        const online_person *p = &online_now.people[who];
        const int ours = mine && p->crew == mine;
        const float reach = (ours ? 90.0f : 34.0f) * minf(zoom, 4), size = lerpf(19, 15, clampf(near[i].d / 25, 0, 1)), w = ui_width(p->name, size);
        const rect plate = { near[i].x - w * 0.5f - 7, near[i].y - size * 1.5f, w + 14, size * 1.42f };
        int free = tag_free[who];
        for (int k = 0; k < used; k++) free &= plate.x > taken[k].x + taken[k].w || plate.x + plate.w < taken[k].x || plate.y > taken[k].y + taken[k].h || plate.y + plate.h < taken[k].y;
        tag_shown[who] += ((float)free - tag_shown[who]) * (1 - expf(-ui.dt * (free ? 9.0f : 16.0f)));
        if (free) taken[used++] = plate;
        const float a = tag_shown[who] * (1 - smoothf(reach * 0.6f, reach, near[i].d)) * (g.scope > 0.5f ? 0.4f : 1);
        if (a < 0.02f) continue;
        ui_box(plate, RGBA(8, 10, 11, (u32)(120 * a)), 3);
        ui_text(near[i].x + 1, plate.y + size * 0.08f + 1, size, RGBA(0, 0, 0, (u32)(200 * a)), CENTER, p->name);
        ui_text(near[i].x, plate.y + size * 0.08f, size, fade(ours ? C_CREW : RGBA(240, 236, 226, 255), a), CENTER, p->name);
    }
}

static int is_mate(u32 i) { const online_person *p = &online_now.people[i]; return i != g.me && p->here && p->pos_known && p->crew && p->crew == online_now.people[g.me].crew; }

void online_compass(vec3 from, float cx, float y, float half, float *best, char *label, size_t size, float *label_x, color *label_c) {
    if (online_now.on) for (u32 i = 0; i < MAX_PLAYERS; i++) {
        if (!is_mate(i)) continue;
        const online_person *p = &online_now.people[i];
        const float d = hypotf(p->pos.x - from.x, p->pos.z - from.z), turn = fmodf(atan2f(from.x - p->pos.x, from.z - p->pos.z) - g.yaw + 21 * PI_F, 2 * PI_F) - PI_F;
        const float x = cx - turn * 260, off = fabsf(x - cx);
        if (d < 3 || off > half) continue;
        ui_box((rect){ x - 5.5f, y + 17.5f, 11, 11 }, RGBA(0, 0, 0, 150), 5.5f);
        ui_box((rect){ x - 4, y + 19, 8, 8 }, C_CREW, 4);
        if (off >= *best) continue;
        *best = off; *label_x = x; *label_c = C_CREW;
        snprintf(label, size, "%s %.0f m", p->name, (double)d);
    }
}

void online_map(float x0, float y0, float size) {
    rect taken[32];
    int used = 0;
    if (online_now.on) for (u32 i = 0; i < MAX_PLAYERS; i++) {
        if (!is_mate(i)) continue;
        const online_person *p = &online_now.people[i];
        const float x = x0 + clampf((p->pos.x + WORLD_HALF) / (2 * WORLD_HALF), 0, 1) * size, y = y0 + clampf((p->pos.z + WORLD_HALF) / (2 * WORLD_HALF), 0, 1) * size, w = ui_width(p->name, 14) + 10;
        ui_box((rect){ x - 7, y - 7, 14, 14 }, RGBA(0, 0, 0, 200), 7);
        ui_box((rect){ x - 5, y - 5, 10, 10 }, C_CREW, 5);
        if (ui_hover((rect){ x - 10, y - 10, 20, 20 })) { char t[48]; snprintf(t, sizeof t, "%.0f m away", (double)v3_dist(p->pos, me()->body.pos)); ui_tooltip(p->name, C_CREW, t); }
        const rect b = { minf(x + 10, x0 + size - w), y - 10, w, 20 };
        int free = used < (int)COUNT(taken);
        for (int k = 0; k < used; k++) free &= b.x > taken[k].x + taken[k].w || b.x + b.w < taken[k].x || b.y > taken[k].y + taken[k].h || b.y + b.h < taken[k].y;
        if (!free) continue;
        taken[used++] = b;
        ui_box(b, RGBA(0, 0, 0, 170), 3);
        ui_text(b.x + 5, b.y + 1, 14, C_CREW, LEFT, p->name);
    }
}

int online_keys(const eng_input *in) {
    if (!online_now.on) { tab_at = -1; return 0; }
    if (online_chatting()) {
        if (ui_key(K_ESC)) focus = F_NONE;             /* the field would leave as well, but not in this frame */
        tab_at = -1;
        return 1;
    }
    if (g.win) { tab_at = -1; return 0; }
    /* A tap on Tab is the inventory as ever, holding it shows who is here */
    if (ui_key(K_TAB)) tab_at = g.time;
    else if (tab_at >= 0 && !(in->keys_down[0] >> K_TAB & 1)) { if (g.time - tab_at < 0.22f && !me()->life.dead && !me()->life.sleeping) app_open(WIN_INVENTORY); tab_at = -1; }
    if (ui_key(K_ENTER) || ui_key(K_KP_ENTER)) {
        if (!online_now.can_chat) { hud_note(C_DIM, "There is no chat on this server"); return 0; }
        focus = F_CHAT; talk_fresh = just_opened = 1; line[0] = 0;
        ui_typing();
        return 1;
    }
    return 0;
}

void online_hud(sim *s) {
    static u32 world;                                   /* a new one: nothing of the last is left */
    if (!online_now.on) { if (world) { world = 0; talk = (chat_log){ 0 }; list_shown = hushed_until = 0; memset(tag_shown, 0, sizeof tag_shown); speaking = (talkers){ 0 }; if (focus == F_CHAT) focus = F_NONE; } return; }
    static char told[sizeof online_now.note];
    if (!world) { world = 1; chat_rate_reset(&rate, g.time); told[0] = 0; }
    if (online_now.note[0] && strcmp(told, online_now.note)) { memcpy(told, online_now.note, sizeof told); online_heard(TALK_NEWS, NOBODY, told); }
    const int held = tab_at >= 0 && g.time - tab_at >= 0.22f && !g.win;
    list_shown = clampf(list_shown + (held ? ui.dt : -ui.dt) * 9, 0, 1);
    const int free_view = list_shown <= 0.02f;                       /* the list lies where the others are */
    if (free_view && !g.win && !me()->life.dead && !me()->life.sleeping && set.hud > 0) tags(s);
    if (free_view && !g.win && (set.hud > 0 || online_chatting())) talk_draw();
    if (!free_view) who_draw();
}

/* --- start --- */

void online_ui_init(const char *path, const char *player_name) {
    snprintf(book_path, sizeof book_path, "%s", path);
    book_reset(&book, PROTO_PORT);
    if (player_name) text_clean(session_name, sizeof session_name, player_name);
}
