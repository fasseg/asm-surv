/* asm-surv-server: the world without a window. No Vulkan, no Wayland, no sound: simulation, guard and network. */
#include "net/server.h"
#define link unistd_link              /* sim.h has a type of that name; signal.h brings unistd.h along */
#include <signal.h>
#include <unistd.h>
#undef link
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

static volatile sig_atomic_t g_quit;
static void on_signal(int sig) { (void)sig; g_quit = 1; }

static void make_dirs(const char *path) {
    char p[560];
    snprintf(p, sizeof p, "%s", path);
    for (char *q = p + 1; *q; q++) if (*q == '/') { *q = 0; (void)mkdir(p, 0755); *q = '/'; }
    (void)mkdir(p, 0755);
}
static int find_data(const char *given, char *out, size_t size) {
    char exe[400] = "", tries[7][512];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[n > 0 ? n : 0] = 0;
    char *slash = strrchr(exe, '/');
    if (slash) *slash = 0;
    snprintf(tries[0], sizeof tries[0], "%s", given ? given : "");
    snprintf(tries[1], sizeof tries[1], "%s/../data", exe);
    snprintf(tries[2], sizeof tries[2], "%s/../share/asm-surv-server/data", exe);  /* installed: the server's own copy */
    snprintf(tries[3], sizeof tries[3], "%s/../share/asm-surv/data", exe);     /* or the game's */
    snprintf(tries[4], sizeof tries[4], "data");
    snprintf(tries[5], sizeof tries[5], "%s/../common/data", exe);             /* build/asm-surv-server in the source tree */
    snprintf(tries[6], sizeof tries[6], "common/data");
    for (int i = given ? 0 : 1; i < (given ? 1 : 7); i++) {
        char probe[600];
        snprintf(probe, sizeof probe, "%s/items.def", tries[i]);
        if (!access(probe, R_OK)) { snprintf(out, size, "%s", tries[i]); return 0; }
    }
    return -1;
}
static int read_key(const char *text, u8 out[SEC_KEY]) {
    for (int i = 0; i < SEC_KEY; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            const char ch = text[i * 2 + k];
            const int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
            if (d < 0) return -1;
            v = v * 16 + d;
        }
        out[i] = (u8)v;
    }
    const char end = text[SEC_KEY * 2];
    return end && end != '\n' && end != '\r' && end != ' ' && end != '#' ? -1 : 0;
}
static i64 now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (i64)t.tv_sec * 1000000000 + t.tv_nsec; }

/* A list of keys: a line of 64 hex digits each, # for remarks */
static int read_keys(const char *path, u8 (*keys)[SEC_KEY], int max) {
    FILE *const f = fopen(path, "r");
    char line[256];
    int n = 0;
    if (!f) die("%s cannot be read", path);
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        if (n == max || read_key(line, keys[n])) die("%s: a line is 64 hex digits, and there are at most %d", path, max);
        n++;
    }
    fclose(f);
    return n;
}

/* The world is written from a copy and on another thread: a tick never waits for the disk. sim_save keeps the files
 * before it (FILE.1 ...), and FILE is there at every moment. state: 0 idle, 1 writing, 2 written, 3 failed */
static struct { pthread_t thread; atomic_int state; sim *copy; const char *path; i64 began; } saver;
static void *write_world(void *arg) {
    (void)arg;
    atomic_store(&saver.state, sim_save(saver.copy, saver.path) ? 3 : 2);
    return 0;
}
static void save_done(int wait) {
    int st = atomic_load(&saver.state);
    if (!st || (st == 1 && !wait)) return;
    pthread_join(saver.thread, 0);
    st = atomic_exchange(&saver.state, 0);
    if (st != 2) log_msg("the world could NOT be written to %s", saver.path);
    else log_msg("world saved (%.1f s)", (double)(now_ns() - saver.began) / 1e9);
}
static void save_world(server *sv, int wait) {
    save_done(wait);
    if (atomic_load(&saver.state)) return;                  /* the last one is still being written: the next turn then */
    sim_copy_state(server_sim(sv), saver.copy);
    saver.began = now_ns();
    atomic_store(&saver.state, 1);
    if (pthread_create(&saver.thread, 0, write_world, 0)) { atomic_store(&saver.state, 0); log_msg("no thread to write the world with"); return; }
    save_done(wait);
}

static void usage(void) {
    printf("asm-surv-server [options]\n"
           "  --world FILE      the world: loaded if it is there, written every five minutes and when the server is stopped\n"
           "                    (default: world.sav next to the key; FILE.1 to FILE.3 are the ones before)\n"
           "  --no-save         the world is made anew and never written\n"
           "  --seed N          the world to make when there is none yet (default: 1)\n"
           "  --map NAME        and its map: dry (the default) or region, the five lands of before. A world that is there keeps its own\n"
           "  --port N          UDP port (default: %d)\n"
           "  --bind ADDRESS    listen on this address only\n"
           "  --name TEXT       shown in server lists\n"
           "  --password TEXT   asked of everybody who joins\n"
           "  --slots N         players at once, up to %d (default: %d)\n"
           "  --pvp             players can hurt each other\n"
           "  --raze            players can damage what others built\n"
           "  --decay DAYS      what somebody built falls to ruins when nobody of their crew came for so long (default: 0, never)\n"
           "  --newcomers N     keys never seen here that one address may bring in a day (default: 8; 0: any number)\n"
           "  --key FILE        the server's identity (default: in the user's data folder; made on first start)\n"
           "  --admins FILE     whose console lines are obeyed: a line of 64 hex digits per key (the game prints one's own on joining)\n"
           "  --wardens FILE    keys of the owner's agents: they are sent the guard's cases, and play like anybody else\n"
           "  --bans FILE       who is banned, by key (default: bans.txt next to the key; `ban`, `unban`, `bans` in an admin's console)\n"
           "  --guard FILE      what the guard remembers of players (default: guard.dat next to the key)\n"
           "  --cases FILE      a line of JSON for every case the guard opens (default: cases.jsonl next to the key)\n"
           "  --no-guard        limits only: nothing is watched, nobody is thrown out\n"
           "  --data DIR        the game's .def files\n"
           "  --quiet           no line for every join\n", PROTO_PORT, MAX_PLAYERS, MAX_PLAYERS);
}

int main(int argc, char **argv) {
    static content c;
    static sec_identity id;
    const char *data = 0, *bind = 0, *name = "asm-surv", *password = 0, *key = 0, *admins = 0, *wardens = 0, *guard_file = 0, *case_file = 0, *ban_file = 0, *world_file = 0;
    char data_dir[512], key_path[600], guard_path[600], case_path[600], ban_path[600], world_path[600];
    static u8 admin_keys[64][SEC_KEY], warden_keys[64][SEC_KEY];
    int admin_count = 0, warden_count = 0, guarded = 1, saving = 1, newcomers = 8;
    u64 seed = 1;
    world_map map = MAP_DRY;
    int gen = WORLD_GEN, port = PROTO_PORT, slots = MAX_PLAYERS, quiet = 0;
    sim_rules rules = { 0 };
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--seed") && v) seed = strtoull(argv[++i], 0, 10);
        else if (!strcmp(a, "--map") && v) {
            int m = 0;
            while (m < MAP_COUNT && strcmp(v, map_ids[m])) m++;
            if (m == MAP_COUNT) die("--map is dry or region");
            map = (world_map)m; i++;
        }
        else if (!strcmp(a, "--port") && v) port = clampi(atoi(argv[++i]), 1, 65535);
        else if (!strcmp(a, "--bind") && v) bind = argv[++i];
        else if (!strcmp(a, "--name") && v) name = argv[++i];
        else if (!strcmp(a, "--password") && v) password = argv[++i];
        else if (!strcmp(a, "--slots") && v) slots = clampi(atoi(argv[++i]), 1, MAX_PLAYERS);
        else if (!strcmp(a, "--key") && v) key = argv[++i];
        else if (!strcmp(a, "--data") && v) data = argv[++i];
        else if (!strcmp(a, "--admins") && v) admins = argv[++i];
        else if (!strcmp(a, "--guard") && v) guard_file = argv[++i];
        else if (!strcmp(a, "--cases") && v) case_file = argv[++i];
        else if (!strcmp(a, "--no-guard")) guarded = 0;
        else if (!strcmp(a, "--wardens") && v) wardens = argv[++i];
        else if (!strcmp(a, "--bans") && v) ban_file = argv[++i];
        else if (!strcmp(a, "--world") && v) world_file = argv[++i];
        else if (!strcmp(a, "--no-save")) saving = 0;
        else if (!strcmp(a, "--decay") && v) rules.decay = (u8)clampi(atoi(argv[++i]), 0, 255);
        else if (!strcmp(a, "--newcomers") && v) newcomers = clampi(atoi(argv[++i]), 0, 1 << 20);
        else if (!strcmp(a, "--pvp")) rules.pvp = 1;
        else if (!strcmp(a, "--raze")) rules.raze = 1;
        else if (!strcmp(a, "--quiet")) quiet = 1;
        else { usage(); return strcmp(a, "--help") != 0; }
    }
    if (find_data(data, data_dir, sizeof data_dir)) die("the game's data was not found; say where with --data DIR");
    if (content_load(&c, data_dir)) die("%s", c.error);
    if (sec_init()) die("no cryptography");
    {
        const char *base = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
        char dir[520];
        const char *const slash = key ? strrchr(key, '/') : 0;
        /* A key of one's own: all the other files lie beside it, as the help says, and nothing goes to the user's folder */
        if (key) snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash > key ? slash - key : 1) : 1, slash ? key : ".");
        else if (base && base[0] == '/') snprintf(dir, sizeof dir, "%s/asm-surv", base); else snprintf(dir, sizeof dir, "%s/.local/share/asm-surv", home ? home : ".");
        if (!key || !guard_file || !case_file || !ban_file || (saving && !world_file)) make_dirs(dir);
        snprintf(ban_path, sizeof ban_path, "%s/bans.txt", dir);
        snprintf(world_path, sizeof world_path, "%s/world.sav", dir);
        if (!ban_file) ban_file = ban_path;
        if (!world_file) world_file = world_path;
        snprintf(key_path, sizeof key_path, "%s/server.key", dir);
        snprintf(guard_path, sizeof guard_path, "%s/guard.dat", dir);
        snprintf(case_path, sizeof case_path, "%s/cases.jsonl", dir);
        if (!key) key = key_path;
        if (!guard_file) guard_file = guard_path;
        if (!case_file) case_file = case_path;
    }
    if (admins) admin_count = read_keys(admins, admin_keys, COUNT(admin_keys));
    if (wardens) warden_count = read_keys(wardens, warden_keys, COUNT(warden_keys));
    if (sec_identity_load(&id, key, 1)) die("the server's key %s cannot be read or made (it must be readable by its owner only)", key);

    server_config cfg = { .c = &c, .seed = seed, .map = map, .gen = gen, .rules = rules, .guard = { .watch = (u8)guarded, .decoys = (u8)guarded, .kick_proven = (u8)guarded }, .quiet = quiet,
                          .admins = admin_keys, .admin_count = admin_count, .wardens = warden_keys, .warden_count = warden_count, .ban_file = ban_file, .newcomers = newcomers,
                          .guard_file = guarded ? guard_file : 0, .case_file = guarded ? case_file : 0 };
    host_defaults(&cfg.host, 1);
    cfg.host.identity = &id; cfg.host.bind = bind; cfg.host.port = (u16)port; cfg.host.name = name; cfg.host.password = password; cfg.host.max_conns = (u16)slots;
    if (saving && !access(world_file, F_OK)) {
        /* A world that is there is never made anew over: what cannot be read stops the server, the files before it are FILE.1 ... */
        char error[256] = "";
        double time = 0;
        if (save_peek(world_file, &seed, &map, &gen, &time)) die("%s is no world of this game. Move it away, or put one of %s.1 to .3 in its place", world_file, world_file);
        log_msg("loading %s (world %llu, %s, %.1f h old) ...", world_file, (unsigned long long)seed, map_names[map], time / 3600);
        cfg.world = sim_create(&c, seed, map, gen);
        if (sim_load(cfg.world, world_file, error, sizeof error)) die("%s: %s. Move it away, or put one of %s.1 to .3 in its place", world_file, error, world_file);
        cfg.seed = seed; cfg.map = map; cfg.gen = gen;
    } else log_msg("making world %llu, %s ...", (unsigned long long)seed, map_names[map]);
    server *const sv = server_create(&cfg);
    if (!sv) die("port %d is taken, or the address is not ours", port);
    log_msg("asm-surv-server \"%s\" on UDP port %d, map %s, %d slots%s%s, %d admins%s", name, port, map_names[map], slots, rules.pvp ? ", player damage on" : "", password ? ", password" : "", admin_count, guarded ? "" : ", unguarded");

    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0);
    if (saving) {
        saver.path = world_file;
        saver.copy = malloc(sizeof(sim));
        if (!saver.copy) die("out of memory");
        memset(saver.copy, 0, sizeof(sim));                 /* touched once, so that the first copy does not wait for the memory */
        log_msg("the world is kept in %s", world_file);
    }
    const i64 step = 1000000000 / SIM_HZ;
    i64 next = now_ns(), worst = 0, sum = 0, report = next, saved = next;
    u64 ticks = 0, behind = 0;
    while (!g_quit) {
        const i64 t0 = now_ns();
        server_tick(sv);
        const i64 took = now_ns() - t0;
        worst = took > worst ? took : worst; sum += took; ticks++;
        next += step;
        const i64 now = now_ns();
        if (now - next > 250000000) { behind += (u64)((now - next) / step); next = now; }       /* too far behind to catch up: the world loses that time */
        if (now < next) { const struct timespec until = { next / 1000000000, next % 1000000000 }; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, 0); }
        if (saving && now - saved > 300ll * 1000000000) { save_world(sv, 0); saved = now; }
        if (saving) save_done(0);
        if (now - report > 60ll * 1000000000) {
            server_stats st;
            server_get_stats(sv, &st);
            if (st.players && !quiet) log_msg("%d players, tick %.2f ms on average, %.2f ms at worst, %llu ticks lost", st.players, (double)sum / (double)ticks / 1e6, (double)worst / 1e6, (unsigned long long)behind);
            report = now; worst = sum = 0; ticks = behind = 0;
        }
    }
    log_msg("closing");
    if (saving) save_world(sv, 1);
    server_destroy(sv);
    return 0;
}
