/* asm-surv-server: the world without a window. No Vulkan, no Wayland, no sound: simulation, guard and network. */
#include "net/server.h"
#define link unistd_link              /* sim.h has a type of that name; signal.h brings unistd.h along */
#include <signal.h>
#include <unistd.h>
#undef link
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
    char exe[400] = "", tries[6][512];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[n > 0 ? n : 0] = 0;
    char *slash = strrchr(exe, '/');
    if (slash) *slash = 0;
    snprintf(tries[0], sizeof tries[0], "%s", given ? given : "");
    snprintf(tries[1], sizeof tries[1], "%s/../data", exe);
    snprintf(tries[2], sizeof tries[2], "%s/../share/asm-surv/data", exe);     /* installed */
    snprintf(tries[3], sizeof tries[3], "data");
    snprintf(tries[4], sizeof tries[4], "%s/../common/data", exe);             /* build/asm-surv-server in the source tree */
    snprintf(tries[5], sizeof tries[5], "common/data");
    for (int i = given ? 0 : 1; i < (given ? 1 : 6); i++) {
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

static void usage(void) {
    printf("asm-surv-server [options]\n"
           "  --seed N          the world to make (default: 1)\n"
           "  --port N          UDP port (default: %d)\n"
           "  --bind ADDRESS    listen on this address only\n"
           "  --name TEXT       shown in server lists\n"
           "  --password TEXT   asked of everybody who joins\n"
           "  --slots N         players at once, up to %d (default: %d)\n"
           "  --pvp             players can hurt each other\n"
           "  --raze            players can damage what others built\n"
           "  --key FILE        the server's identity (default: in the user's data folder; made on first start)\n"
           "  --admins FILE     whose console lines are obeyed: a line of 64 hex digits per key (the game prints one's own on joining)\n"
           "  --guard FILE      what the guard remembers of players (default: guard.dat next to the key)\n"
           "  --cases FILE      a line of JSON for every case the guard opens (default: cases.jsonl next to the key)\n"
           "  --no-guard        limits only: nothing is watched, nobody is thrown out\n"
           "  --data DIR        the game's .def files\n"
           "  --quiet           no line for every join\n", PROTO_PORT, MAX_PLAYERS, MAX_PLAYERS);
}

int main(int argc, char **argv) {
    static content c;
    static sec_identity id;
    const char *data = 0, *bind = 0, *name = "asm-surv", *password = 0, *key = 0, *admins = 0, *guard_file = 0, *case_file = 0;
    char data_dir[512], key_path[600], guard_path[600], case_path[600];
    static u8 admin_keys[64][SEC_KEY];
    int admin_count = 0, guarded = 1;
    u64 seed = 1;
    int port = PROTO_PORT, slots = MAX_PLAYERS, quiet = 0;
    sim_rules rules = { 0 };
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--seed") && v) seed = strtoull(argv[++i], 0, 10);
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
        if (base && base[0] == '/') snprintf(dir, sizeof dir, "%s/asm-surv", base); else snprintf(dir, sizeof dir, "%s/.local/share/asm-surv", home ? home : ".");
        if (!key || !guard_file || !case_file) make_dirs(dir);
        snprintf(key_path, sizeof key_path, "%s/server.key", dir);
        snprintf(guard_path, sizeof guard_path, "%s/guard.dat", dir);
        snprintf(case_path, sizeof case_path, "%s/cases.jsonl", dir);
        if (!key) key = key_path;
        if (!guard_file) guard_file = guard_path;
        if (!case_file) case_file = case_path;
    }
    if (admins) {
        FILE *f = fopen(admins, "r");
        char line[256];
        if (!f) die("%s cannot be read", admins);
        while (fgets(line, sizeof line, f)) {
            u8 k[SEC_KEY];
            if (line[0] == '#' || line[0] == '\n') continue;
            if (admin_count == COUNT(admin_keys) || read_key(line, k)) die("%s: a line is 64 hex digits, and there are at most %d", admins, (int)COUNT(admin_keys));
            memcpy(admin_keys[admin_count++], k, SEC_KEY);
        }
        fclose(f);
    }
    if (sec_identity_load(&id, key, 1)) die("the server's key %s cannot be read or made (it must be readable by its owner only)", key);

    server_config cfg = { .c = &c, .seed = seed, .rules = rules, .guard = { .watch = (u8)guarded, .decoys = (u8)guarded, .kick_proven = (u8)guarded }, .quiet = quiet,
                          .admins = admin_keys, .admin_count = admin_count, .guard_file = guarded ? guard_file : 0, .case_file = guarded ? case_file : 0 };
    host_defaults(&cfg.host, 1);
    cfg.host.identity = &id; cfg.host.bind = bind; cfg.host.port = (u16)port; cfg.host.name = name; cfg.host.password = password; cfg.host.max_conns = (u16)slots;
    log_msg("making world %llu ...", (unsigned long long)seed);
    server *const sv = server_create(&cfg);
    if (!sv) die("port %d is taken, or the address is not ours", port);
    log_msg("asm-surv-server \"%s\" on UDP port %d, %d slots%s%s, %d admins%s", name, port, slots, rules.pvp ? ", player damage on" : "", password ? ", password" : "", admin_count, guarded ? "" : ", unguarded");

    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0);
    const i64 step = 1000000000 / SIM_HZ;
    i64 next = now_ns(), worst = 0, sum = 0, report = next;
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
        if (now - report > 60ll * 1000000000) {
            server_stats st;
            server_get_stats(sv, &st);
            if (st.players && !quiet) log_msg("%d players, tick %.2f ms on average, %.2f ms at worst, %llu ticks lost", st.players, (double)sum / (double)ticks / 1e6, (double)worst / 1e6, (unsigned long long)behind);
            report = now; worst = sum = 0; ticks = behind = 0;
        }
    }
    log_msg("closing");
    server_destroy(sv);
    return 0;
}
