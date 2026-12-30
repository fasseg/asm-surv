/* make load-test: a full house on the real server program, over real UDP on this machine, in real time.
 * 116 walkers without a world of their own, 6 hunters who see what a player sees and aim as a hand does, and 6 cheats,
 * one of each kind. Asked: does the server keep its 60 ticks, what does everybody get and send, does its memory grow,
 * is every cheat noticed, and no honest player?   load_test SERVER [seconds] [players] */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"
#include "net/client.h"
#include "guard/guard.h"
#define link unistd_link              /* sim.h has a type of that name */
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#undef link

/* APART: ticks between two joining. All come from one address, of which the server takes 20 handshake packets a second; each needs 3 */
enum { SEED = 7, PORT = 27997, HUNTERS = 6, APART = 12 };
typedef enum trick { HONEST_WALKER, HONEST_HUNTER, FAST_CLOCK, SNAP_AIM, SEES_THROUGH_WALLS, BAD_ORDERS, FLOOD_OF_ORDERS, FLOOD_OF_CHAT, TRICKS } trick;
static const char *const trick_names[TRICKS] = { "walker", "hunter", "fast clock", "snap aim", "sees through walls", "bad orders", "flood of orders", "flood of chat" };
typedef struct bot { client *cl; sec_identity id; sim *s; trick kind; rng dice; sim_input in; float yaw, pitch, bent; int turn_left, clock; u64 rx0, tx0; int out, reason; i64 out_at; u32 strikes, shots, hits; u64 shot_at; char name[24];
    u32 prey; int bored; } bot;     /* whom the one who sees through walls follows, + 1 */
static bot bots[MAX_PLAYERS];
static int count = MAX_PLAYERS;

static i64 clock_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (i64)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
static float roll(bot *b) { return rng_f(&b->dice); }

static void walk(bot *b, int tick) {
    if (b->turn_left-- <= 0) { b->turn_left = 60 + (int)(roll(b) * 300); b->bent = (roll(b) - 0.5f) * 0.05f; b->in.sprint = roll(b) < 0.3f; b->in.move_z = roll(b) < 0.85f ? -1 : 0; b->in.crouch = roll(b) < 0.05f; }
    b->yaw = remainderf(b->yaw + b->bent * (0.5f + 0.5f * sinf((float)tick * 0.021f)), 2 * PI_F);
    b->pitch = -0.1f + 0.15f * sinf((float)tick * 0.013f);
    b->in.yaw = b->yaw; b->in.pitch = b->pitch;
    b->in.jump = roll(b) < 0.004f;
    b->in.attack = (tick / 40) % 9 == 0;
}
/* Who is nearest: a creature, or a person too, this client knows of. hidden: only one behind something. 2 for a person */
static int nearest(const bot *b, float reach, int hidden, int people, vec3 *at) {
    const sim *const s = b->s;
    const u32 me = client_me(b->cl);
    const vec3 eye = player_eye(s, me);
    float best = reach;
    int found = 0;
    for (int k = 0; k < s->creature_top + s->player_top; k++) {
        vec3 p;
        if (k < s->creature_top) {
            const creature *const c = &s->creatures[k];
            if (!c->used || c->mode == CM_DEAD) continue;
            p = v3_add(c->body.pos, v3(0, s->c->creatures[c->def].height * 0.5f, 0));
        } else {
            const u32 who = (u32)(k - s->creature_top);
            if (who == me || !people || !player_active(s, who) || s->players[who].life.dead) continue;
            p = v3_add(s->players[who].body.pos, v3(0, 1.1f, 0));
        }
        const float d = v3_dist(p, eye);
        if (d >= best) continue;
        ray_hit hit;
        const int covered = phys_raycast(s->phys, eye, v3_norm(v3_sub(p, eye)), maxf(d - 0.3f, 0.1f), BODY_SOLID, PHYS_NONE, &hit);
        if (covered != hidden) continue;
        best = d; *at = p; found = 1 + (k >= s->creature_top);
    }
    return found;
}
static void look_at(const bot *b, vec3 at, float *yaw, float *pitch, float *dist) {
    const vec3 to = v3_sub(at, player_eye(b->s, client_me(b->cl)));
    *yaw = atan2f(-to.x, -to.z); *pitch = atan2f(to.y, hypotf(to.x, to.z)); *dist = v3_len(to);
}
static int armed(const bot *b) { return b->kind == HONEST_HUNTER || b->kind == SNAP_AIM; }
static void hunt(bot *b, int tick, int i) {
    vec3 at;
    float yaw, pitch, dist;
    int found = nearest(b, 45, 0, 1, &at);
    if (!found) {
        /* nobody in sight: towards whoever is next, or on */
        walk(b, tick);
        b->in.attack = 0;
        if (nearest(b, 250, 1, 1, &at) || nearest(b, 250, 0, 1, &at)) { look_at(b, at, &yaw, &pitch, &dist); b->yaw = remainderf(b->yaw + clampf(remainderf(yaw + 0.3f - b->yaw, 2 * PI_F) * 0.02f, -0.05f, 0.05f), 2 * PI_F); b->in.yaw = b->yaw; b->in.move_z = -1; b->in.sprint = 1; }
        return;
    }
    look_at(b, at, &yaw, &pitch, &dist);
    if (b->kind == SNAP_AIM) {
        /* looks elsewhere, is on the spot in one tick, shoots, and looks away again */
        const int beat = tick % 90;
        b->in = (sim_input){ .move_z = dist > 12 ? -1 : 0 };
        b->in.yaw = beat >= 40 && beat < 60 ? yaw : remainderf(yaw + 0.5f, 2 * PI_F);
        b->in.pitch = beat >= 40 && beat < 60 ? pitch : -0.05f;
        b->in.attack = beat >= 40 && beat < 50;
        b->strikes += beat == 40;
        b->yaw = b->in.yaw; b->pitch = b->in.pitch;
        return;
    }
    /* a wrist: 7 rad/s at most, never quite still, never quite on the spot */
    yaw += 0.02f * sinf((float)(tick + i * 17) * 0.11f); pitch += 0.015f * sinf((float)(tick + i * 5) * 0.07f);
    const float dy = remainderf(yaw - b->yaw, 2 * PI_F), dp = pitch - b->pitch;
    b->yaw = remainderf(b->yaw + clampf(dy * 0.25f, -0.12f, 0.12f), 2 * PI_F);
    b->pitch = clampf(b->pitch + clampf(dp * 0.25f, -0.08f, 0.08f), -1.4f, 1.4f);
    const int on = fabsf(dy) < 0.05f && fabsf(dp) < 0.05f;
    b->in = (sim_input){ .yaw = b->yaw, .pitch = b->pitch, .move_z = dist > 12 ? -1 : 0, .aim = dist < 30, .attack = on && (tick + i * 3) % 100 < 10 };
    b->strikes += b->in.attack && (tick + i * 3) % 100 == 0;
}
/* Walks about, and his eyes stay on somebody behind something, until they are gone or a second in the open */
static void stare(bot *b, int tick) {
    const sim *const s = b->s;
    const u32 me = client_me(b->cl);
    const vec3 eye = player_eye(s, me);
    float yaw, pitch, dist, best = 100;
    vec3 at = eye;
    ray_hit hit;
    walk(b, tick);
    if (b->prey) {
        const u32 who = b->prey - 1;
        at = v3_add(s->players[who].body.pos, v3(0, 1.1f, 0));
        const float d = v3_dist(at, eye);
        b->bored = phys_raycast(s->phys, eye, v3_norm(v3_sub(at, eye)), maxf(d - 0.3f, 0.1f), BODY_SOLID, PHYS_NONE, &hit) ? 0 : b->bored + 1;
        if (!player_active(s, who) || s->players[who].life.dead || d < 2 || d > 120 || b->bored > SIM_HZ) b->prey = 0;
    }
    const int seek = !b->prey;
    for (u32 k = 0; seek && k < (u32)s->player_top; k++) {
        if (k == me || !player_active(s, k) || s->players[k].life.dead) continue;
        const vec3 p = v3_add(s->players[k].body.pos, v3(0, 1.1f, 0));
        const float d = v3_dist(p, eye);
        if (d < 4 || d >= best || !phys_raycast(s->phys, eye, v3_norm(v3_sub(p, eye)), d - 0.3f, BODY_SOLID, PHYS_NONE, &hit)) continue;
        best = d; at = p; b->bored = 0; b->prey = k + 1;
    }
    if (!b->prey) return;
    look_at(b, at, &yaw, &pitch, &dist);
    b->yaw = b->in.yaw = yaw; b->pitch = b->in.pitch = clampf(pitch, -1.4f, 1.4f);
}

static void play(bot *b, int i, int tick) {
    sim_cmd cmd[40];
    int n = 0;
    #define ORDER(...) cmd[n++] = (sim_cmd){ __VA_ARGS__, .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } }
    const int dead = b->s && b->s->players[client_me(b->cl)].life.dead;
    switch (b->kind) {
    case HONEST_HUNTER: case SNAP_AIM: if (!dead) hunt(b, tick, i); break;
    case SEES_THROUGH_WALLS: if (!dead) stare(b, tick); break;
    default: walk(b, tick); break;
    }
    if (!armed(b) && roll(b) < 1.0f / 150) ORDER(.kind = CMD_SELECT_HOTBAR, .a = (u32)(roll(b) * HOTBAR));
    if (armed(b) && !dead && tick % 60 == 0) {
        const player *const p = &b->s->players[client_me(b->cl)];
        if (p->hotbar != 1) ORDER(.kind = CMD_SELECT_HOTBAR, .a = 1);
        else if (!stack_empty(&p->bag[1]) && !p->bag[1].charge && p->reload <= 0) ORDER(.kind = CMD_RELOAD);
    }
    if (roll(b) < 1.0f / 400) ORDER(.kind = CMD_INTERACT);
    if (!armed(b) && roll(b) < 1.0f / 900) ORDER(.kind = CMD_SORT_BAG);
    if (roll(b) < 1.0f / 1200) ORDER(.kind = CMD_EMOTE, .a = (u32)(roll(b) * EMOTE_COUNT));     /* a wave now and then, as people do */
    if (tick % 600 == i) ORDER(.kind = CMD_RESPAWN);              /* does nothing to the living */
    if (b->kind == BAD_ORDERS && tick % 120 == 0) ORDER(.kind = CMD_USE_ITEM, .a = 5000);
    if (b->kind == FLOOD_OF_ORDERS) for (int k = 0; k < 20; k++) ORDER(.kind = CMD_SELECT_HOTBAR, .a = (u32)k % HOTBAR);
    if (b->kind == FLOOD_OF_CHAT && tick % 6 == 0) client_say(b->cl, CHAT_ALL, "buy my torches");
    else if (roll(b) < 1.0f / 7200) client_say(b->cl, CHAT_ALL, "nice weather today");
    client_tick(b->cl, &b->in, cmd, n);
}

static int proc_number(pid_t pid, const char *what) {
    char path[64], line[256];
    int v = 0;
    snprintf(path, sizeof path, "/proc/%d/status", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) if (!strncmp(line, what, strlen(what))) v = atoi(line + strlen(what));
    fclose(f);
    return v;
}
static double proc_cpu(pid_t pid) {
    char path[64], line[1024];
    unsigned long long user = 0, kernel = 0;
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (fgets(line, sizeof line, f)) { const char *p = strrchr(line, ')'); if (p) (void)sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &user, &kernel); }
    fclose(f);
    return (double)(user + kernel) / (double)sysconf(_SC_CLK_TCK);
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("load_test SERVER [seconds] [players]\n"); return 1; }
    const int seconds = argc > 2 ? atoi(argv[2]) : 60;
    count = argc > 3 ? clampi(atoi(argv[3]), 16, MAX_PLAYERS) : MAX_PLAYERS;
    char dir[] = "/tmp/asm-surv-load-XXXXXX", path[8][96], port[16], seed[16];
    (void)crowd; (void)now_ms;
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    if (sec_init() || !mkdtemp(dir)) return 1;
    static const char *const files[] = { "key", "world.sav", "bans.txt", "guard.dat", "cases.jsonl", "log" };
    for (int i = 0; i < 6; i++) snprintf(path[i], sizeof path[i], "%s/%s", dir, files[i]);
    snprintf(port, sizeof port, "%d", PORT); snprintf(seed, sizeof seed, "%d", SEED);
    sim *const model = sim_create(&C, SEED, MAP_REGION, WORLD_GEN);
    if (!model) return 1;
    const u64 land = proto_terrain_hash(model->ground), layout = proto_layout_hash(model->layout);
    /* The world they come back to: ten groups around the start, rifles for the hunters and for the snap aim */
    sim_go_online(model);
    const vec3 start = model->players[0].body.pos;
    for (int i = 0; i < count; i++) {
        bot *const b = &bots[i];
        b->kind = i < HUNTERS ? HONEST_HUNTER : i < HUNTERS + TRICKS - 2 ? (trick)(FAST_CLOCK + i - HUNTERS) : HONEST_WALKER;
        b->dice.state = 1000 + (u64)i * 77; b->yaw = roll(b) * 6;
        snprintf(b->name, sizeof b->name, "Bot %d", i);
        sec_identity_make(&b->id);
        if (b->kind != HONEST_WALKER) {
            terrain *const land_too = malloc(sizeof *land_too);
            if (!land_too) return 1;
            memcpy(land_too, model->ground, sizeof *land_too);
            b->s = sim_create_on(&C, SEED, land_too);
            if (!b->s) return 1;
        }
        if (!i) { memcpy(model->players[0].id, b->id.pk, 32); sim_player_leave(model, 0); }      /* the first one belongs to nobody yet */
        const int who = sim_player_join(model, b->id.pk, b->name);
        if (who < 0) { printf("no place for %s\n", b->name); return 1; }
        const float round = (float)(i % 10) * 0.6283f;
        for (int k = 0; k < 40; k++) {
            put_player(model, (u32)who, start.x + 130 * cosf(round) + (roll(b) - 0.5f) * 40, start.z + 130 * sinf(round) + (roll(b) - 0.5f) * 40);
            if (model->players[who].body.pos.y > SEA_LEVEL + 0.5f) break;
        }
        if (armed(b)) {
            player_give(model, (u32)who, stack_make(&C, item_of("rifle_bolt"), 1, 60));
            for (int k = 0; k < 8; k++) player_give(model, (u32)who, stack_make(&C, item_of("rifle_round"), 60, 60));
        }
    }
    if (sim_save(model, path[1])) { printf("the world cannot be written\n"); return 1; }
    const pid_t pid = fork();
    if (!pid) {
        const int out = open(path[5], O_WRONLY | O_CREAT, 0644);
        dup2(out, 1); dup2(out, 2);
        execl(argv[1], argv[1], "--seed", seed, "--port", port, "--bind", "127.0.0.1", "--newcomers", "0", "--pvp", "--key", path[0], "--world", path[1], "--bans", path[2], "--guard", path[3], "--cases", path[4], "--data", "common/data", (char *)0);
        _exit(127);
    }
    sleep(2);
    const i64 t0 = clock_us();
    i64 settled = 0, report = 0;
    double cpu0 = 0;
    int rss0 = 0, late = 0;
    printf("minute  playing  server MB  CPU %%   down kB/s (most)   up kB/s   bots' lost ticks\n");
    for (int tick = 0;; tick++) {
        const i64 due = t0 + (i64)tick * 1000000 / SIM_HZ, now = clock_us();
        if (now < due) usleep((useconds_t)(due - now)); else if (now > due + 100000) late++;
        int playing = 0;
        for (int i = 0; i < count; i++) {
            bot *const b = &bots[i];
            if (tick == i * APART) {
                client_config cfg = { .c = &C, .address = "127.0.0.1", .port = PORT, .name = b->name };
                host_defaults(&cfg.host, 0);
                cfg.host.identity = &b->id;
                b->cl = client_create(&cfg);
                if (!b->cl) { printf("no socket for %d\n", i); kill(pid, SIGTERM); return 1; }
            }
            if (!b->cl || b->out) continue;
            const client_state st = client_update(b->cl);
            if (st == CL_MAKING) { if (b->s) client_attach(b->cl, b->s); else client_attach_bare(b->cl, land, layout); }
            if (st == CL_ENDED) { const char *text; b->out = 1; b->reason = client_reason(b->cl, &text); b->out_at = now - t0; printf("        %s (%s) is out after %.0f s: %s\n", b->name, trick_names[b->kind], (double)b->out_at * 1e-6, net_reason_text(b->reason)); fflush(stdout); continue; }
            if (st != CL_PLAYING) continue;
            playing++;
            play(b, i, tick);
            if (b->kind == FAST_CLOCK && tick % 2) play(b, i, tick);          /* half as fast again */
            proto_chat line;
            while (client_chat_next(b->cl, &line)) {}
            if (b->s) {
                const u32 me = client_me(b->cl);
                for (int k = 0; k < b->s->event_count; k++) {
                    const sim_event *const e = &b->s->events[k];
                    b->shots += e->kind == EV_SHOT && e->who == me;
                    b->hits += e->kind == EV_PLAYER_HURT && e->who != me && b->s->tick - b->shot_at < 30;
                    if (e->kind == EV_SHOT && e->who == me) b->shot_at = b->s->tick;
                }
                b->s->event_count = 0;
            }
        }
        const i64 at = clock_us();
        if (!settled && tick > count * APART + 15 * SIM_HZ) {
            settled = report = at; cpu0 = proc_cpu(pid); rss0 = proc_number(pid, "VmRSS:");
            for (int i = 0; i < count; i++) if (bots[i].cl) { host_stats hs; if (!host_get_stats(client_host(bots[i].cl), client_conn(bots[i].cl), &hs)) { bots[i].rx0 = hs.chan.rx_bytes; bots[i].tx0 = hs.chan.tx_bytes; } }
        }
        if (settled && at - report >= 60000000 - 8000) {
            static double cpu_was; static u64 rx_was[MAX_PLAYERS], tx_was[MAX_PLAYERS]; static int first = 1;
            if (first) { first = 0; cpu_was = cpu0; for (int i = 0; i < count; i++) { rx_was[i] = bots[i].rx0; tx_was[i] = bots[i].tx0; } }
            const double span = (double)(at - report) * 1e-6, cpu = proc_cpu(pid);
            double down = 0, top = 0, up = 0; int n = 0;
            for (int i = 0; i < count; i++) {
                host_stats hs;
                if (bots[i].out || host_get_stats(client_host(bots[i].cl), client_conn(bots[i].cl), &hs)) continue;
                const double d = (double)(hs.chan.rx_bytes - rx_was[i]) / span / 1000;
                down += d; top = fmax(top, d); n++;
                if (bots[i].kind <= HONEST_HUNTER) up = fmax(up, (double)(hs.chan.tx_bytes - tx_was[i]) / span / 1000);
                rx_was[i] = hs.chan.rx_bytes; tx_was[i] = hs.chan.tx_bytes;
            }
            printf("%6.0f  %7d  %9.1f  %5.0f  %9.2f (%5.2f)  %8.2f   %d\n", (double)(at - settled) / 6e7, playing, proc_number(pid, "VmRSS:") / 1024.0, (cpu - cpu_was) / span * 100, down / maxi(n, 1), top, up, late);
            fflush(stdout);
            report = at; cpu_was = cpu;
        }
        if (settled && at - settled >= (i64)seconds * 1000000) break;
        if (waitpid(pid, 0, WNOHANG) == pid) { printf("THE SERVER IS GONE; its log: %s\n", path[5]); return 1; }
    }
    int honest_out = 0, honest = 0, strikes = 0;
    for (int i = 0; i < count; i++) if (bots[i].kind <= HONEST_HUNTER) { honest++; honest_out += bots[i].out; strikes += (int)bots[i].strikes; }
    printf("memory of the server: %.1f MB when all were in, %.1f MB at the end\n", rss0 / 1024.0, proc_number(pid, "VmRSS:") / 1024.0);
    printf("honest players: %d, put out: %d; the hunters struck %d times\n", honest, honest_out, strikes);
    for (int i = 0; i < count; i++) if (armed(&bots[i])) printf("  %-8s %-20s pulled the trigger %u times, %u shots, about %u hits\n", bots[i].name, trick_names[bots[i].kind], bots[i].strikes, bots[i].shots, bots[i].hits);
    /* the server's word on everybody: by key, from its cases */
    guard *const g = guard_create(1, (guard_rules){ .watch = 1 });
    kill(pid, SIGTERM);
    int status = 0;
    waitpid(pid, &status, 0);
    printf("the server closed with %d\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    int wrong = honest_out;
    if (guard_load(g, path[3])) for (u32 id = 1; id < GUARD_RECORDS; id++) {
        const guard_record *const r = guard_find(g, id);
        if (!r) continue;
        for (int i = 0; i < count; i++) {
            if (memcmp(r->key, bots[i].id.pk, GUARD_KEY)) continue;
            if (bots[i].kind <= HONEST_HUNTER && r->verdict == VERDICT_CLEAR && guard_score(r) < 1) continue;
            static const char *const words[] = { "clear", "suspect", "CASE", "PROVEN" };
            printf("  %-8s %-20s %-8s score %5.1f:", bots[i].name, trick_names[bots[i].kind], words[r->verdict & 3], (double)guard_score(r));
            for (int k = 0; k < EVI_COUNT; k++) if (r->count[k]) printf(" %s x%u", evidence_name((evidence)k), r->count[k]);
            printf("\n");
            wrong += bots[i].kind <= HONEST_HUNTER && r->verdict != VERDICT_CLEAR;
        }
    } else printf("  the guard kept no file\n");
    printf("honest players accused or put out: %d\nfiles of the server: %s\n", wrong, dir);
    return wrong || !WIFEXITED(status) || WEXITSTATUS(status);
}
