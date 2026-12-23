/* SAMPLE DATA, nothing here is real: people, crews, chat, servers and errors to look at the screens without a
 * network. Only reached through the cheat command `ui.demo`; it overwrites online_now after app/online.c filled it. */
#include "ui/online.h"
#include "app/lobby.h"
#include <stdio.h>
#include <stdlib.h>

online_demo online_demo_now;
static int no_chat, crowd;

static const char *const first_names[] = { "Ada", "J\u00fcrgen", "Mirela", "Oskar", "Yusuf", "Fran\u00e7oise", "Bj\u00f8rn", "Dee", "Tomasz", "Ines", "Wren", "\u00c5sa", "Kofi", "Lin", "Petra", "Sol" };
static const char *const last_names[] = { "", "Rust", "of the Marsh", "77", "WWWWWWWWWWWWWWW", "Holm", "the Loud", "x" };
static const char *const crew_names[] = { "", "Tin Roof", "Wanderers of the Coast", "MMMMMMMMMMMMMMMMMMMMMMM" };

static const char *const said[] = {
    "Anybody near the old mill? I have two spare antitoxins.", "On my way, five minutes.", "quit; god 1; give rifle", "%s %n %d %p",
    "The raiders came through the marsh last night and took the whole north wall with them, so whoever is up there: bring planks, nails, and somebody who can shoot straight.",
    "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW",
    "\x1b[31mred\x07 \u202e turned \u4e2d\u6587", "Gr\u00fc\u00dfe aus dem S\u00fcden", "ok" };

static void talk(void) {
    for (int i = 0; i < (int)COUNT(said); i++) online_heard(i % 3 == 1 ? TALK_CREW : TALK_ALL, i == 1 ? g.me : (u32)(i + 1) % MAX_PLAYERS, said[i]);
    online_heard(TALK_NEWS, NOBODY, "Mirela joined");
}

/* The real rules in the world one plays alone: it is shared from now on, with people who only stand there */
static void crew_world(int invited) {
    static const char *const names[] = { "Mirela", "Oskar Holm", "Yusuf the Loud", "Ines", "WWWWWWWWWWWWWWWWWWWWWWW" };
    sim *const s = g.s;
    if (!s || s->rules.online) return;
    sim_go_online(s);
    u32 slot[COUNT(names)], who[COUNT(names)];
    for (u32 i = 0; i < COUNT(names); i++) {
        const u8 key[32] = { (u8)(i + 1) };
        const int at = sim_player_join(s, key, names[i]);
        if (at < 0) return;
        slot[i] = (u32)at; who[i] = s->players[at].person;
        s->players[at].body.pos = v3_add(me()->body.pos, v3(3.0f + (float)i, 0.2f, -4));
    }
    const u32 lead = invited ? slot[0] : g.me, mine = me()->person;
    sim_cmd c = { .kind = CMD_CREW, .a = CREW_CREATE, .text = "Tin Roof" };
    people_command(s, lead, &c);
    for (u32 i = 1; i < 3; i++) {
        people_command(s, lead, &(sim_cmd){ .kind = CMD_CREW, .a = CREW_INVITE, .b = who[i] });
        people_command(s, slot[i], &(sim_cmd){ .kind = CMD_CREW, .a = CREW_ACCEPT });
    }
    if (invited) people_command(s, lead, &(sim_cmd){ .kind = CMD_CREW, .a = CREW_INVITE, .b = mine });
    /* Somebody else's crate, 60 m to the east */
    vec3 at = v3_add(me()->body.pos, v3(60, 0, 0));
    at.y = terrain_height(s->ground, at.x, at.z);
    s->players[slot[3]].body.pos = v3_add(at, v3(2, 0.2f, 0));
    s->players[slot[3]].cheats.build_free = 1;
    build_command(s, slot[3], &(sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)content_find_piece(s->c, "chest_wood"), .pos = at });
}

void online_demo_command(int argc, const char **argv) {
    const char *what = argc > 1 ? argv[1] : "1";
    const int n = argc > 2 ? atoi(argv[2]) : 0;
    if (!strcmp(what, "people")) { online_demo_now.on = 1; online_demo_now.people = clampi(n, 1, MAX_PLAYERS); }
    else if (!strcmp(what, "servers")) { online_demo_now.on = 1; online_demo_now.servers = clampi(n, 0, 64); }
    else if (!strcmp(what, "crowd")) { online_demo_now.on = 1; crowd = clampi(n, 0, MAX_PLAYERS); scene_crowd(crowd, 0); }
    else if (!strcmp(what, "chat")) talk();
    else if (!strcmp(what, "crew")) crew_world(argc > 2 && !strcmp(argv[2], "invited"));
    else if (!strcmp(what, "host")) online_host_save("");
    else if (!strcmp(what, "nochat")) no_chat = 1;
    else if (!strcmp(what, "hush")) online_hushed((float)n);
    else if (!strcmp(what, "error")) { online_open(); g.win = WIN_ONLINE; online_show_failure(n, argc > 3, argc > 4 ? argv[4] : ""); }
    else if (!strcmp(what, "key")) {
        u8 a[32], b[32];
        for (int i = 0; i < 32; i++) { a[i] = (u8)hash_u32((u32)i); b[i] = (u8)hash_u32((u32)i + 99); }
        online_open(); g.win = WIN_ONLINE;
        online_demo_now.on = 1;
        online_show_key_change(a, b);
    } else { online_demo_now = (online_demo){ .on = atoi(what) != 0, .people = 9, .servers = 7 }; no_chat = 0; }
}

static void sample_name(int i, char *out, size_t size) {
    const char *last = last_names[(i / 3) % (int)COUNT(last_names)];
    char all[96];
    snprintf(all, sizeof all, "%s%s%s", first_names[i % (int)COUNT(first_names)], last[0] ? " " : "", last);
    if (i >= (int)COUNT(first_names) * 2) snprintf(all + strlen(all), 16, "%d", i);
    text_clean(out, size, all);
}

void online_demo_frame(void) {
    if (!online_demo_now.on || g.mode != MODE_GAME) return;
    online_feed *const f = &online_now;
    memset(f, 0, sizeof *f);
    f->on = 1; f->can_chat = !no_chat; f->can_kick = f->can_ban = 1; f->slots = 128;
    snprintf(f->note, sizeof f->note, "Welcome. This line is the server's note, and it is sample data too.");
    f->stay = 30; f->stay_fight = 300;
    text_clean(f->server, sizeof f->server, "Sample data: the long winter on the drowned coast");
    for (int i = 0; i < maxi(online_demo_now.people, crowd); i++) {
        online_person *const p = &f->people[((int)g.me + i) % MAX_PLAYERS];
        p->here = 1; p->admin = i == 3; p->id = 1000 + (u64)i;
        p->ping_ms = (u16)(12 + hash_u32((u32)i) % (i % 9 ? 160 : 900));
        p->crew = i % 5 < 2 && i < 12 ? 1 : (u16)(hash_u32((u32)i + 5) % 4);
        sample_name(i, p->name, sizeof p->name);
        text_clean(p->crew_name, sizeof p->crew_name, crew_names[p->crew]);
        if (p->crew == 1) { p->pos_known = 1; p->pos = v3_add(me()->body.pos, v3(sinf((float)i * 2.1f) * 150 * (float)i, 0, cosf((float)i * 2.1f) * 90 * (float)i)); }
    }
    f->ban_count = 3;
    for (int i = 0; i < 3; i++) { f->bans[i].id = (u64)i + 1; sample_name(i * 7 + 2, f->bans[i].name, sizeof f->bans[i].name); }
}

int online_demo_lan(lobby_info *out, int max) {
    const int n = mini(online_demo_now.servers, max);
    for (int i = 0; i < n; i++) {
        lobby_info *const s = &out[i];
        *s = (lobby_info){ .state = LOBBY_THERE, .players = i == 2 ? 128 : (i * 13) % 60, .slots = i == 2 ? 128 : 64, .password = i & 1, .same_version = i != 3, .same_content = i != 4, .ping_ms = i ? (float)(i * i * 23) : 0.4f };
        s->key[0] = (u8)(i + 1);
        snprintf(s->address, sizeof s->address, i == 5 ? "[2001:db8:85a3:1234:5678:8a2e:370:%d]:24650" : "192.168.1.%d", 20 + i);
        text_clean(s->name, sizeof s->name, i == 1 ? "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW" : i == 5 ? "The long winter on the drowned coast, no griefing" : i % 2 ? "Sample shelter" : "Sample: the marsh");
    }
    return n;
}
