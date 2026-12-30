/* Start-up, the main loop, input and saves. */
#include "app/commands.h"
#include "app/lobby.h"
#include "app/online.h"
#include "ui/crew.h"
#include "ui/online.h"
#include "ui/screens.h"
#include "world/caves.h"
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#define link unistd_link              /* sim.h has a type of that name */
#include <unistd.h>
#undef link

app g;
char app_data_dir[512];
char app_shot_dir[560];
static char save_dir[512], config_path[560], pak_path[560], sound_dir[560];
static const char *shot_path, *script_path; static int validate, bench, start_seed_given; static u64 start_seed; static const char *start_load;
static int start_gen = WORLD_GEN;       /* --gen: ground as older versions made it, to compare or for scripts that know their way there */
static world_map start_map = MAP_DRY;   /* --map: of the world --seed makes or --host opens */
static int width = 1920, height = 1080, quit_after_script;
static online_options net;              /* --connect, --host */
static char next_shot[512];

void app_shot(const char *path) { snprintf(next_shot, sizeof next_shot, "%s", path); }

/* --- commands to the simulation --- */
void app_command(const sim_cmd *cmd) { if (g.s && g.cmd_count < (int)COUNT(g.cmds)) { g.cmds[g.cmd_count] = *cmd; g.cmds[g.cmd_count++].who = (u8)g.me; } }
void app_cmd(cmd_kind kind, u32 a, u32 b, u32 n) { const sim_cmd c = { .kind = kind, .a = a, .b = b, .n = n, .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } }; app_command(&c); }

static u32 box_seen = NONE32, dev_seen = NONE32; static int unseen;
static int shows_box, shows_bench;                     /* the window was opened by app_follow_opened: at all, at a station */
void app_open(window w) {
    if (g.win == w) return;
    if (g.win == WIN_NONE || w == WIN_NONE) ui_beep(w ? 3 : 4);
    if (w == WIN_NONE && g.s && (me()->open_container != NONE32 || me()->open_device != NONE32)) app_cmd(CMD_CLOSE, 0, 0, 0);
    if (w == WIN_NONE) shows_box = shows_bench = 0;
    g.win = w;
}

/* --- worlds are made on another thread --- */
typedef struct job { pthread_t thread; atomic_int state; u64 seed; world_map map; int gen; char path[640]; char error[256]; sim *result; } job;   /* state: 0 idle 1 busy 2 done */
static job maker; static float maker_time;

/* --test-cave: every world made here has the cave of the tests in the hillside nearest to the start */
static int test_cave;
static sim *create_world(u64 seed, world_map map, int gen) {
    if (!test_cave) return sim_create(&g.c, seed, map, gen);
    terrain *t = calloc(1, sizeof *t);
    if (!t) return 0;
    terrain_generate(t, seed, map, gen);
    vec3 at; float yaw;
    if (cave_test_site(t, &at, &yaw)) { t->gen = WORLD_GEN; cave_test_add(t, at.x, at.z, yaw); }
    return sim_create_on(&g.c, seed, t);
}

static void *make_world(void *arg) {
    job *j = arg;
    j->result = 0;
    if (j->path[0]) {
        double time;
        if (save_peek(j->path, &j->seed, &j->map, &j->gen, &time)) snprintf(j->error, sizeof j->error, "The save can't be read");
        else {
            sim *s = create_world(j->seed, j->map, j->gen);
            if (s && sim_load(s, j->path, j->error, sizeof j->error)) { sim_destroy(s); s = 0; }
            j->result = s;
        }
    } else if (!(j->result = create_world(j->seed, j->map, j->gen))) snprintf(j->error, sizeof j->error, "Not enough memory");
    atomic_store(&j->state, 2);
    return 0;
}

static void drop_world(void) {
    if (!g.s) return;
    scene_attach(0);
    sim_destroy(g.s);
    g.s = 0;
}

static void start_job(u64 seed, world_map map, const char *path) {
    if (atomic_load(&maker.state)) return;
    online_leave();
    drop_world();
    g.mode = MODE_LOADING;
    g.win = WIN_NONE;
    g.console = g.building = 0;
    g.won = 0;
    maker.seed = seed; maker.map = map; maker.gen = start_gen;
    snprintf(maker.path, sizeof maker.path, "%s", path);
    maker.error[0] = 0;
    maker_time = 0;
    atomic_store(&maker.state, 1);
    if (pthread_create(&maker.thread, 0, make_world, &maker)) { atomic_store(&maker.state, 0); g.mode = MODE_TITLE; log_msg("cannot start a thread"); }
}

void game_new(u64 seed, world_map map) { start_job(seed, map, ""); }

void game_online(const online_options *want) {
    if (atomic_load(&maker.state) || online_active()) return;
    online_options opt = *want;
    drop_world();
    g.win = WIN_NONE;
    g.console = g.building = 0;
    g.won = 0;
    opt.key = net.key;
    maker_time = 0;
    g.mode = online_start(&opt) ? MODE_TITLE : MODE_LOADING;
}

int game_save_path(char *out, size_t size, const char *name) {
    if (!name[0] || name[0] == '.' || strchr(name, '/')) return -1;
    return snprintf(out, size, "%s/%s.sav", save_dir, name) < (int)size ? 0 : -1;
}
void game_load(const char *name) {
    char path[640];
    if (game_save_path(path, sizeof path, name) || access(path, R_OK)) { log_msg("no save called '%s'", name); return; }
    snprintf(g.save_name, sizeof g.save_name, "%s", name);
    start_job(0, MAP_REGION, path);   /* the save says which world it is */
}

/* Saving works on a copy, so the game never waits for the disk */
static struct { pthread_t thread; atomic_int state; sim *copy; char path[640]; } saver;
static void *write_save(void *arg) {
    (void)arg;
    char older[700], newer[700];
    for (int i = 3; i > 0; i--) {
        snprintf(older, sizeof older, "%s.%d", saver.path, i);
        if (i > 1) { snprintf(newer, sizeof newer, "%s.%d", saver.path, i - 1); (void)rename(newer, older); }
        else { (void)unlink(older); (void)linkat(AT_FDCWD, saver.path, AT_FDCWD, older, 0); }
    }
    atomic_store(&saver.state, sim_save(saver.copy, saver.path) ? 3 : 2);
    return 0;
}
static void saver_poll(int wait) {
    int st = atomic_load(&saver.state);
    if (!st) return;
    if (st == 1 && !wait) return;
    pthread_join(saver.thread, 0);
    st = atomic_exchange(&saver.state, 0);
    if (g.s) hud_note(st == 2 ? C_GOOD : C_BAD, st == 2 ? "Saved" : "Saving failed");
    if (st != 2) log_msg("could not write %s", saver.path);
}
int game_save(const char *name) {
    const sim *const hosted = online_world();
    if (!g.s || (online_active() && !hosted)) return -1;       /* a world on somebody else's server is theirs to keep */
    saver_poll(1);
    if (game_save_path(saver.path, sizeof saver.path, name)) return -1;
    if (!saver.copy && !(saver.copy = calloc(1, sizeof(sim)))) return -1;
    if (hosted) sim_copy_state(hosted, saver.copy); else memcpy(saver.copy, g.s, sizeof(sim));
    atomic_store(&saver.state, 1);
    if (pthread_create(&saver.thread, 0, write_save, 0)) { atomic_store(&saver.state, 0); return -1; }
    return 0;
}
void game_leave(void) { saver_poll(1); online_leave(); drop_world(); g.me = 0; g.mode = MODE_TITLE; g.win = WIN_NONE; g.building = 0; g.won = 0; }

static int newer_first(const void *a, const void *b) { const i64 x = ((const save_info *)a)->written, y = ((const save_info *)b)->written; return x < y ? 1 : x > y ? -1 : 0; }
int saves_list(save_info *out, int max) {
    DIR *d = opendir(save_dir);
    if (!d) return 0;
    int n = 0;
    for (struct dirent *e; n < max && (e = readdir(d));) {
        const size_t len = strlen(e->d_name);
        if (len < 5 || len >= 64 || strcmp(e->d_name + len - 4, ".sav")) continue;
        char path[840];
        snprintf(path, sizeof path, "%s/%s", save_dir, e->d_name);
        struct stat st;
        if (stat(path, &st) || save_peek(path, &out[n].seed, &out[n].map, 0, &out[n].time)) continue;
        snprintf(out[n].name, sizeof out[n].name, "%.*s", (int)len - 4, e->d_name);
        out[n++].written = st.st_mtime;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, newer_first);
    return n;
}

/* --- script: console lines, plus
 *   wait <frames>, ready (until the world is loaded)
 *   key <code> [frames], type <text>, mouse <x> <y> (0..1 of the window), button <mask> [frames], turn <dx> <dy>, wheel <n>, focus <0|1> --- */
static FILE *script; static int script_wait, script_ready;
static eng_input fake = { .focused = 1 }; static int fake_on, key_left[256], button_left; static u32 button_mask;

static const eng_input *input_get(float w, float h) {
    static eng_input out;
    if (!fake_on) return eng_input_get();
    eng_input now = fake;
    now.mouse_x *= w; now.mouse_y *= h;
    for (int i = 0; i < 256; i++) {
        const int down = key_left[i] > 0, was = out.keys_down[i >> 6] >> (i & 63) & 1;
        const u64 bit = 1ull << (i & 63);
        if (down) { now.keys_down[i >> 6] |= bit; key_left[i]--; }
        if (down && !was) { now.keys_pressed[i >> 6] |= bit; now.keys_typed[i >> 6] |= bit; }
        if (!down && was) now.keys_released[i >> 6] |= bit;
    }
    now.buttons = button_left > 0 ? button_mask : 0;
    if (button_left > 0) button_left--;
    now.buttons_pressed = now.buttons & ~out.buttons;
    out = now;
    fake.mouse_dx = fake.mouse_dy = fake.wheel = 0;
    memset(fake.text, 0, sizeof fake.text);
    return &out;
}
static int script_input(const char *line) {
    int a, n = 2;
    float x, y;
    if (sscanf(line, "key %d %d", &a, &n) >= 1) { if (a >= 0 && a < 256) key_left[a] = n; }
    else if (sscanf(line, "button %d %d", &a, &n) >= 1) { button_mask = (u32)a; button_left = n; }
    else if (sscanf(line, "mouse %f %f", &x, &y) == 2) { fake.mouse_x = x; fake.mouse_y = y; }
    else if (sscanf(line, "turn %f %f", &x, &y) == 2) { fake.mouse_dx = x; fake.mouse_dy = y; }
    else if (sscanf(line, "wheel %f", &x) == 1) fake.wheel = x;
    else if (sscanf(line, "focus %d", &a) == 1) fake.focused = a != 0;
    else if (!strncmp(line, "type ", 5)) snprintf(fake.text, sizeof fake.text, "%.31s", line + 5);
    else return 0;
    fake_on = 1;
    return 1;
}
/* `measure <frames> [name]`: medians of a frame's time by the clock and of the engine's pass times, to stdout.
 * The clock is only worth something when what is compared takes turns within one run. */
enum { MEASURE_MAX = 1024, MEASURE_SETTLE = 48, MEASURE_ROWS = 21 };
static int measure_left, measure_frames; static char measure_name[32]; static float measured[MEASURE_ROWS][MEASURE_MAX]; static u64 measure_t;
static int by_size(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static int measure_step(void) {
    if (!measure_left) return 0;
    eng_pass_time t[MEASURE_ROWS - 1];
    const u32 n = eng_pass_times(t, MEASURE_ROWS - 1);
    const u64 now = eng_time_ns();
    const int at = measure_frames - measure_left;
    if (at >= 0) {
        measured[0][at] = (float)((double)(now - measure_t) / 1e6);
        for (u32 i = 0; i < n; i++) measured[1 + i][at] = t[i].ms;
    }
    measure_t = now;
    if (--measure_left) return 1;
    float mid[MEASURE_ROWS], gpu = 0;
    for (u32 i = 0; i <= n; i++) { qsort(measured[i], (size_t)measure_frames, sizeof(float), by_size); mid[i] = measured[i][measure_frames / 2]; if (i > 1) gpu += mid[i]; }
    printf("measure %s: frame %.2f ms, CPU %.2f, GPU %.2f =", measure_name, (double)mid[0], (double)mid[1], (double)gpu);
    for (u32 i = 1; i < n; i++) printf(" %.8s %.2f", t[i].name, (double)mid[1 + i]);
    printf("\n");
    fflush(stdout);
    return 0;
}

static int shot_wait;                                  /* frames left for the picture of --shot to be written */
static void script_step(void) {
    if (shot_wait && !--shot_wait) eng_quit();
    if (!script) return;
    if (script_ready) { if (g.mode != MODE_GAME) return; script_ready = 0; }
    if (script_wait > 0) { script_wait--; return; }
    if (measure_step()) return;
    char line[1024];
    while (fgets(line, sizeof line, script)) {
        line[strcspn(line, "\n")] = 0;
        int n;
        if (!line[0] || line[0] == '#') continue;
        if (sscanf(line, "wait %d", &n) == 1) { script_wait = n; return; }
        if (!strcmp(line, "ready")) { script_ready = 1; return; }
        measure_name[0] = 0;
        if (sscanf(line, "measure %d %31s", &n, measure_name) >= 1) { measure_frames = clampi(n, 1, MEASURE_MAX); measure_left = measure_frames + MEASURE_SETTLE; return; }
        if (script_input(line)) continue;
        console_exec(line);
    }
    fclose(script);
    script = 0;
    if (shot_path) { app_shot(shot_path); shot_wait = 4; } else if (quit_after_script) eng_quit();
}

/* --- benchmark: a fixed walk through the start area, one run per preset --- */
static int bench_frame, bench_preset = -1; static double bench_cpu, bench_gpu, bench_max; static u64 bench_t0;
static void bench_step(void) {
    enum { WARM = 60, RUN = 180 };
    if (g.mode != MODE_GAME) return;
    if (bench_preset < 0 || bench_frame == WARM + RUN) {
        if (bench_preset >= 0) {
            const double ms = (double)(eng_time_ns() - bench_t0) / 1e6 / RUN;
            printf("preset %d: %.2f ms a frame (%.0f fps), CPU %.2f ms, GPU %.2f ms, worst GPU sum %.2f ms\n", bench_preset, ms, 1000 / ms, bench_cpu / RUN, bench_gpu / RUN, bench_max);
            eng_pass_time t[20];
            const u32 n = eng_pass_times(t, 20);
            for (u32 i = 0; i < n; i++) printf("  %.8s %.2f", t[i].name, (double)t[i].ms);
            printf("\n");
            fflush(stdout);
        }
        if (++bench_preset == 4) { eng_quit(); return; }
        cvar_set("r.preset", (float)bench_preset);
        cvar_set("r.vsync", 0);
        cvar_set("r.fps_cap", 0);
        bench_frame = 0;
        bench_cpu = bench_gpu = bench_max = 0;
    }
    if (bench_frame == WARM) bench_t0 = eng_time_ns();
    g.yaw = (float)bench_frame / (WARM + RUN) * 2 * PI_F;
    g.pitch = -0.05f;
    if (bench_frame >= WARM) {
        eng_pass_time t[20];
        const u32 n = eng_pass_times(t, 20);
        double sum = 0;
        for (u32 i = 1; i < n; i++) sum += (double)t[i].ms;
        bench_cpu += (double)t[0].ms;
        bench_gpu += sum;
        if (sum > bench_max) bench_max = sum;
    }
    bench_frame++;
}

/* --- start-up --- */
static void log_to_console(const char *line) { console_print("%s", line); }
static void ui_noise(int kind) {
    static const char *const names[] = { "ui_hover", "ui_click", "ui_error", "ui_open", "ui_close" };
    audio_play(audio_sound(names[clampi(kind, 0, 4)]), BUS_UI, 1, 1);
}

/* --record: what a player would hear, without a sound server. 16-bit stereo WAV at 48 kHz */
static const char *record_path;
static FILE *record;
static u32 record_frames;
static void record_header(void) {
    const u32 bytes = record_frames * 4, h[11] = { 0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 1 | 2 << 16, 48000, 192000, 4 | 16 << 16, 0x61746164, bytes };
    rewind(record);
    fwrite(h, sizeof h, 1, record);
}
static void record_step(void) {
    float mix[800 * 2]; i16 out[800 * 2];                      /* one frame at 60 Hz */
    audio_render(mix, 800);
    for (int i = 0; i < 1600; i++) out[i] = (i16)lrintf(clampf(mix[i], -1, 1) * 32767);
    fwrite(out, sizeof out, 1, record);
    record_frames += 800;
}

static void on_init(void *user) {
    (void)user;
    eng_texture_detail(settings_texture_skip(), assets_whole_textures);
    if (eng_scene_load(pak_path, 131072 - 16)) die("cannot load %s", pak_path);
    assets_init(&g.c);
    scene_init();
    scene_attach(0);
    if (record_path) {
        if (!(record = fopen(record_path, "wb"))) die("cannot write %s", record_path);
        record_header();
        if (audio_init_offline(sound_dir)) die("no sounds in %s", sound_dir);
    } else if (!g.headless && audio_init(sound_dir)) log_msg("no sound: PipeWire can't be reached");
    ui_sound(ui_noise);
    if (script_path && !(script = fopen(script_path, "r"))) die("cannot read %s", script_path);
    if (net.address || net.host) game_online(&net);
    else if (start_load) game_load(start_load);
    else if (start_seed_given || bench) game_new(start_seed, start_map);
}

static void on_shutdown(void *user) {
    (void)user;
    if (atomic_load(&maker.state)) { pthread_join(maker.thread, 0); if (maker.result) sim_destroy(maker.result); }
    if (g.s && !g.headless && (online_world() || (!online_active() && !me()->life.dead))) game_save(g.save_name);
    saver_poll(1);
    online_leave();
    lobby_close();
    if (!g.headless) cvar_save(config_path);
    if (record) { record_header(); fclose(record); }
    audio_shutdown();
}

/* --- input --- */
static int free_mouse(void) { return g.mode != MODE_GAME || g.win || g.console || g.won > 0 || online_chatting() || (g.s && me()->life.dead); }

static void build_click(void) {
    sim *s = g.s;
    if (g.build_tool == BUILD_PLACE) {
        if (!g.ghost.ok && !me()->cheats.build_free) { ui_beep(2); return; }
        const sim_cmd c = { .kind = CMD_BUILD, .a = (u32)g.build_def, .pos = g.ghost.pos, .yaw = g.ghost.yaw };
        app_command(&c);
        return;
    }
    if (me()->target.kind != BODY_PIECE || !s->pieces[me()->target.index].used) { ui_beep(2); return; }
    const u32 at = me()->target.index;
    char whose[64];
    if (g.build_tool != BUILD_REPAIR && piece_refused(s, at, whose, sizeof whose)) { ui_beep(2); hud_note(C_BAD, "%s", whose); return; }
    if (g.build_tool == BUILD_REPAIR) app_cmd(CMD_REPAIR_PIECE, at, 0, 0);
    else if (g.build_tool == BUILD_UPGRADE) app_cmd(CMD_UPGRADE_PIECE, at, 0, 0);
    else if (g.build_tool == BUILD_REMOVE) app_cmd(CMD_REMOVE_PIECE, at, 0, 0);
    else {
        const u16 d = s->pieces[at].device;
        if (d == NONE16) { ui_beep(2); hud_note(C_BAD, "That isn't a device"); return; }
        if (g.link_from == NONE32) { g.link_from = d; ui_beep(1); }
        else { if (g.link_from != d) app_cmd(CMD_LINK, g.link_from, d, (u32)(g.build_tool - BUILD_LINK_POWER)); g.link_from = NONE32; }
    }
}

#define DOWN(k) (in->keys_down[(k) >> 6] >> ((k) & 63) & 1)

/* In these windows the feet stay free. Ctrl is not among the keys: there it takes half a stack */
static int walks_in(window w) { return w == WIN_INVENTORY || w == WIN_CRAFT || w == WIN_STATION || w == WIN_RESEARCH; }
static void walk_keys(const eng_input *in, sim_input *held) {
    held->move_x = (float)DOWN(K_D) - (float)DOWN(K_A);
    held->move_z = (float)DOWN(K_S) - (float)DOWN(K_W);   /* -z is forward */
    held->jump = (u8)DOWN(K_SPACE);
    held->sprint = (u8)DOWN(K_LSHIFT);
}

/* What is asked for in this frame needs him to stand: the order and the next step would reach the world together, and the step wins */
static int asks_to_stand(const sim_cmd *c) { return c->kind == CMD_INTERACT || c->kind == CMD_SLEEP || (c->kind == CMD_EMOTE && c->a < EMOTE_COUNT && emote_seconds[c->a] <= 0); }
/* On a server the last steps wait in a queue when the order arrives, and would wake or raise him at once: there it follows a moment later */
static sim_cmd stand_cmds[4]; static int stand_count; static float stand_at;
static int stand_orders(void) {
    int found = 0, kept = 0;
    if (g.run.on) stand_count = 0;                        /* he was sent on again meanwhile */
    for (int i = 0; i < g.cmd_count; i++) {
        const int stand = asks_to_stand(&g.cmds[i]);
        found |= stand;
        if (stand && g.run.on && online_active() && stand_count < (int)COUNT(stand_cmds)) { stand_cmds[stand_count++] = g.cmds[i]; stand_at = g.time + 0.15f; }
        else g.cmds[kept++] = g.cmds[i];
    }
    g.cmd_count = kept;
    if (stand_count && g.time >= stand_at) { for (int i = 0; i < stand_count; i++) app_command(&stand_cmds[i]); stand_count = 0; }
    return found;
}
static void auto_run(const eng_input *in, sim_input *held) {
    static u32 had_focus;
    const int lost = had_focus && !in->focused, menu = g.win >= WIN_PAUSE, stands = stand_orders(), keys = !ui.typing && !g.console && !online_chatting() && !menu, asked = g.run_key;
    const survival *const l = &me()->life;
    had_focus = in->focused;
    g.run_key = 0;
    const autorun_in now = {
        .toggle = (keys && ui_key(K_T) && !console_bound(K_T)) || asked == 3 || (asked && (asked == 1) != g.run.on),      /* a key of the player's own goes first */
        .forward = keys && ui_key(K_W), .back = keys && ui_key(K_S), .pace = keys && !g.win && ui_key(K_LSHIFT),          /* in a window Shift-click moves things over */
        .stop = lost || l->dead || l->sleeping || g.won > 0 || (keys && ui_key(K_E)) || stands || SEA_LEVEL + g.s->weather.flood - me()->body.pos.y > 1.25f,
        .sprinting = me()->sprinting, .stamina = l->stamina };
    const int pace = autorun_step(&g.run, &now);
    if (!pace || menu) return;                            /* a menu holds him, and he goes on after it */
    held->move_z = -1;
    held->sprint = pace == 2;
}

static void game_keys(const eng_input *in, sim_input *held) {
    sim *s = g.s;
    const int wheel = emote_keys(in, !g.win && !online_chatting() && !me()->life.sleeping && !me()->life.dead && g.won <= 0);
    if (online_keys(in)) return;
    if (me()->life.sleeping) { if (ui_key(K_E) || ui_key(K_SPACE) || ui_key(K_ESC)) app_cmd(CMD_SLEEP, 0, 0, 0); return; }
    if (me()->life.dead || g.won > 0) return;
    int used_e = 0;                                         /* it closed a window: not to open the same one again */
    if (!ui.typing) {
        const struct { int key; window win; } keys[] = { { K_TAB, WIN_INVENTORY }, { K_I, WIN_INVENTORY }, { K_C, WIN_CRAFT }, { K_B, WIN_BUILD }, { K_N, WIN_RESEARCH }, { K_M, WIN_MAP }, { K_O, WIN_CREW } };
        for (size_t i = 0; i < COUNT(keys); i++) if (ui_key(keys[i].key) && g.win < WIN_PAUSE && (keys[i].win != WIN_CREW || s->rules.online) && !(online_now.on && keys[i].key == K_TAB && !g.win)) { app_open(g.win == keys[i].win ? WIN_NONE : keys[i].win); break; }
        if (g.win && g.win < WIN_PAUSE && ui_key(K_E)) { app_open(WIN_NONE); used_e = 1; }
    }
    if (ui_key(K_ESC) && !wheel && !online_escape() && !split_escape() && !(g.win == WIN_CREW && crew_escape()) && !ui.typing) {     /* in a text field Esc only leaves the field */
        if (g.building && !g.win) g.building = 0;
        else if (g.win == WIN_SETTINGS || g.win == WIN_LOAD || g.win == WIN_HELP || g.win == WIN_PLAYERS) g.win = WIN_PAUSE;
        else app_open(g.win ? WIN_NONE : WIN_PAUSE);
    }
    if (g.win) { if (walks_in(g.win) && !ui.typing) walk_keys(in, held); return; }
    const float speed = wheel ? 0 : 0.0022f * set.sensitivity * g.fov / maxf(set.fov, 1);
    g.yaw -= in->mouse_dx * speed;
    g.pitch = clampf(g.pitch - in->mouse_dy * speed * (set.invert_y > 0 ? -1 : 1), -1.55f, 1.55f);
    if (g.yaw > PI_F) g.yaw -= 2 * PI_F;
    if (g.yaw < -PI_F) g.yaw += 2 * PI_F;
    walk_keys(in, held);
    held->crouch = (u8)DOWN(K_LCTRL);
    if (wheel) return;                                    /* walking goes on, the mouse is busy */
    for (int i = 0; i < HOTBAR; i++) if (ui_key(K_1 + i)) app_cmd(CMD_SELECT_HOTBAR, (u32)i, 0, 0);
    if (g.building) {
        if (in->wheel != 0) g.build_yaw += (in->wheel > 0 ? 1.0f : -1.0f) * PI_F / 12;
        if (ui_key(K_R)) {
            if (g.build_tool == BUILD_PLACE) g.build_yaw += PI_F / 2;
            else if (g.build_tool <= BUILD_LINK_ITEM && me()->target.kind == BODY_PIECE && s->pieces[me()->target.index].device != NONE16 && sim_may(s, g.me, me()->target.index, RIGHT_CHANGE)) app_cmd(CMD_UNLINK, s->pieces[me()->target.index].device, 0, 0);
        }
        if (ui_key(K_Q)) { g.build_tool = (build_tool)((g.build_tool + 1) % 7); g.link_from = NONE32; if (g.build_tool == BUILD_PLACE && g.build_def < 0) g.build_tool = BUILD_LINK_POWER; }
        if (in->buttons_pressed & 1) build_click();
        if (in->buttons_pressed & 2) { if (g.link_from != NONE32) g.link_from = NONE32; else g.building = 0; }
    } else {
        held->attack = in->buttons & 1;
        held->aim = in->buttons >> 1 & 1;
        static float roll;
        roll += in->wheel;
        if (fabsf(roll) >= 9) { app_cmd(CMD_SELECT_HOTBAR, (u32)((me()->hotbar + (roll > 0 ? 1 : HOTBAR - 1)) % HOTBAR), 0, 0); roll = 0; }
        if (ui_key(K_R)) app_cmd(CMD_RELOAD, 0, 0, 0);
        if (ui_key(K_F)) app_cmd(CMD_USE_ITEM, me()->hotbar, 0, 0);
        if (ui_key(K_G)) app_cmd(CMD_DROP_STACK, me()->hotbar, 0, DOWN(K_LSHIFT) ? 0 : 1);
    }
    if (ui_key(K_E) && !used_e) app_cmd(CMD_INTERACT, 0, 0, 0);
    if (ui_key(K_L)) piece_lock_next(s);
    if (ui_key(K_V)) g.third_person = !g.third_person;
}

static void common_keys(const eng_input *in) {
    if (ui_key(K_GRAVE) && (g.console || !ui.typing)) { g.console = !g.console; ui_beep(g.console ? 3 : 4); }
    if (g.console) { if (ui_key(K_ESC)) g.console = 0; return; }
    if (ui_key(K_F11)) cvar_set("r.fullscreen", set.fullscreen > 0 ? 0 : 1);
    if (ui_key(K_F12)) console_exec("screenshot");
    if (g.s && (online_world() || (!online_active() && !me()->life.dead)) && ui_key(K_F5)) game_save(g.save_name);
    if (g.mode != MODE_LOADING && !online_active() && ui_key(K_F9)) { static save_info l[64]; if (saves_list(l, 64)) { if (online_save_is(l[0].name)) online_host_save(l[0].name); else game_load(l[0].name); } }
    if (!ui.typing) for (int w = 0; w < 4; w++) for (u64 bits = in->keys_pressed[w]; bits; bits &= bits - 1) {
        const char *bound = console_bound(w * 64 + __builtin_ctzll(bits));
        if (bound) console_exec(bound);
    }
}

/* --- the frame --- */
static double tick_ms, left_over; static float save_timer;

u32 app_own_look(void) { return online_own_look(net.key); }
void app_enter_world(sim *s, u32 who) {
    g.s = s;
    g.me = who;
    g.yaw = me()->yaw;
    g.pitch = me()->pitch;
    g.mode = MODE_GAME;
    if (!me()->look) me()->look = app_own_look();      /* alone nobody asked for the key so far */
    person_look(me());
    g.link_from = NONE32;
    g.build_def = -1;
    g.cmd_count = 0;
    left_over = 0;
    save_timer = 0;
    hud_reset();
    box_seen = dev_seen = NONE32; unseen = shows_box = shows_bench = 0;
    scene_attach(g.s);
}
void app_leave_world(void) {
    drop_world();
    g.me = 0; g.mode = MODE_TITLE; g.win = WIN_NONE; g.building = 0; g.won = 0;
}

/* The window of a chest or a station follows the world, which says what is open. Online that is the server's word, a moment
 * after the key; so a window closed meanwhile stays closed, and one opened by hand is not taken away */
void app_follow_opened(void) {
    static int was_dead;                                   /* the world keeps a box open for the dead, and tells them so */
    if (me()->life.dead) { was_dead = 1; box_seen = me()->open_container; dev_seen = me()->open_device; unseen = shows_box = shows_bench = 0; return; }
    if (was_dead) { was_dead = 0; if (me()->open_container != NONE32 || me()->open_device != NONE32) app_cmd(CMD_CLOSE, 0, 0, 0); }
    const u32 crate = me()->open_container, dev = me()->open_device, box_before = box_seen, dev_before = dev_seen;
    box_seen = crate; dev_seen = dev;
    /* closed and opened again faster than the line: open for a second, and nobody shows it */
    unseen = (crate != NONE32 || dev != NONE32) && !g.win ? unseen + 1 : 0;
    if (unseen > SIM_HZ || (dev != dev_before && dev != NONE32) || (crate != box_before && crate != NONE32)) {
        const int bench_open = dev != NONE32 && dev < MAX_DEVICES && g.s->devices[dev].kind == DEVICE_STATION;
        const int study = bench_open && g.s->c->pieces[g.s->pieces[g.s->devices[dev].piece].def].station == STATION_RESEARCH;
        if (!g.win) { app_open(study ? WIN_RESEARCH : bench_open ? WIN_CRAFT : WIN_INVENTORY); shows_box = 1; shows_bench = bench_open; }
    } else if (box_before != NONE32 && crate == NONE32 && dev == NONE32 && g.win == WIN_INVENTORY && shows_box) app_open(WIN_NONE);   /* walked away */
    else if (dev_before != NONE32 && dev == NONE32 && (g.win == WIN_CRAFT || g.win == WIN_STATION || g.win == WIN_RESEARCH) && shows_bench) app_open(WIN_NONE);   /* else it would go on as crafting by hand */
}

static void run_ticks(sim_input *held, double dt) {
    sim *s = g.s;
    const int paused = g.freeze || g.win == WIN_PAUSE || g.win == WIN_SETTINGS || g.win == WIN_LOAD || g.win == WIN_HELP || g.won > 0;
    if (paused) { left_over = 0; if (g.cmd_count && !g.freeze) g.cmd_count = 0; if (!g.freeze || !g.cmd_count) return; }
    left_over = paused ? (double)SIM_DT : left_over + dt;
    if (left_over > 0.1) left_over = 0.1;                      /* after a hitch, slow down instead of spiralling */
    held->yaw = g.yaw;
    held->pitch = g.pitch;
    while (left_over >= (double)SIM_DT) {
        left_over -= (double)SIM_DT;
        const u64 t0 = eng_time_ns();
        scene_before_tick(s);
        sim_tick(s, held, 1, g.cmds, g.cmd_count);              /* a game of one's own: the local player is number 0 */
        g.cmd_count = 0;
        for (int i = 0; i < s->event_count; i++) if (sim_event_for(s, &s->events[i], g.me)) hud_event(s, &s->events[i]);
        scene_after_tick(s);
        const float up = me()->recoil_pitch, side = me()->recoil_yaw;
        (void)up; (void)side;
        app_follow_opened();
        tick_ms += ((double)(eng_time_ns() - t0) / 1e6 - tick_ms) * 0.05;
    }
}

static void game_windows(sim *s) {
    if (g.win == WIN_PAUSE) { pause_draw(); return; }
    if (g.win >= WIN_SETTINGS) { submenu_draw(); return; }
    if (!g.win) return;
    const float w = minf(ui.w - 60, 1500), h = minf(ui.h - 260, 800);
    const rect r = { (ui.w - w) * 0.5f, (ui.h - h) * 0.5f - 14, w, h };
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(6, 8, 9, 90), 0);
    ui_panel(r);
    static const struct { const char *label; window w; } tabs[] = { { "Inventory", WIN_INVENTORY }, { "Crafting", WIN_CRAFT }, { "Research", WIN_RESEARCH }, { "Building", WIN_BUILD }, { "Map", WIN_MAP }, { "Crew", WIN_CREW } };
    for (int i = 0; i < 5 + (s->rules.online != 0); i++) {
        const rect t = { r.x + (float)i * 150, r.y - 42, 146, 40 };
        ui_box(t, C_PANEL, 4);
        if (ui_tab(t, tabs[i].label, g.win == tabs[i].w)) g.win = tabs[i].w;
    }
    if (g.win == WIN_INVENTORY) inventory_draw(s, r);
    if (g.win == WIN_CRAFT || g.win == WIN_STATION) craft_draw(s, r);
    if (g.win == WIN_RESEARCH) research_draw(s, r);
    if (g.win == WIN_BUILD) build_draw(s, r);
    if (g.win == WIN_MAP) map_draw(s, r);
    if (g.win == WIN_CREW) crew_draw(s, r);
    hud_over_window(s, r, r.x + (float)(5 + (s->rules.online != 0)) * 150);
}

static void timings(const eng_frame *f) {
    eng_pass_time t[20];
    const u32 n = eng_pass_times(t, 20);
    float sum = 0, y = 130;
    for (u32 i = 1; i < n; i++) sum += t[i].ms;
    static float smooth;
    smooth += ((float)f->dt * 1000 - smooth) * 0.05f;
    char line[96];
    snprintf(line, sizeof line, "%4.0f fps  %5.2f ms  tick %4.2f ms  GPU %5.2f ms", (double)(1000 / maxf(smooth, 0.01f)), (double)smooth, tick_ms, (double)sum);
    ui_box((rect){ 20, y - 6, 430, 26 + (float)n * 19 + 40 }, RGBA(8, 10, 11, 190), 4);
    ui_mono(30, y, 16, C_ACCENT, line);
    for (u32 i = 0; i < n; i++) { snprintf(line, sizeof line, "%-8.8s %5.2f", t[i].name, (double)t[i].ms); ui_mono(30, y + 24 + (float)i * 19, 15, C_TEXT, line); ui_box((rect){ 170, y + 28 + (float)i * 19, t[i].ms * 25, 10 }, C_COLD, 1); }
    snprintf(line, sizeof line, "%u instances, eye %.1f %.1f %.1f", vis_used(), (double)g.eye.x, (double)g.eye.y, (double)g.eye.z);
    ui_mono(30, y + 28 + (float)n * 19, 15, C_DIM, line);
}

static void on_update(void *user, const eng_frame *f) {
    (void)user;
    g.height = (float)f->height;
    const eng_input *in = input_get((float)f->width, (float)f->height);
    g.aiming = in->buttons >> 1 & 1;
    /* A world on a server keeps real time, also without a window */
    const float dt = g.headless && !online_active() ? 1.0f / 60 : minf((float)f->dt, 0.25f);
    g.time += dt;
    const float ui_scale = set.ui_scale * clampf((float)f->width / (float)f->height / 1.45f, 0.55f, 1);
    ui_begin(in, (float)f->width, (float)f->height, ui_scale, dt, free_mouse());
    common_keys(in);
    script_step();
    if (bench) bench_step();
    saver_poll(0);

    if (online_active()) online_frame(dt);
    online_feed_frame();
    online_demo_frame();
    if (g.mode == MODE_LOADING && online_active() && ui_key(K_ESC) && !g.console) online_cancel();
    if (g.mode == MODE_LOADING) {
        maker_time += dt;
        if (atomic_load(&maker.state) == 2) {
            pthread_join(maker.thread, 0);
            atomic_store(&maker.state, 0);
            if (maker.result) app_enter_world(maker.result, 0);
            else { log_msg("%s", maker.error); g.mode = MODE_TITLE; g.console = 1; }
        }
    }
    float alpha = 1;
    if (g.mode != MODE_GAME) { g.run = (autorun){ 0 }; g.run_key = stand_count = 0; }
    if (g.mode == MODE_GAME) {
        sim_input held = { 0 };
        if (!g.console) game_keys(in, &held); else emote_keys(in, 0);
        auto_run(in, &held);
        if (online_active()) {
            alpha = online_ticks(&held, dt);
            save_timer += dt;
            if (set.autosave > 0 && save_timer > set.autosave * 60 && online_world() && !g.headless) { save_timer = 0; game_save(g.save_name); }
        } else {
            run_ticks(&held, (double)dt);
            alpha = (float)(left_over / (double)SIM_DT);
            save_timer += dt;
            if (set.autosave > 0 && save_timer > set.autosave * 60 && !me()->life.dead && !g.headless) { save_timer = 0; game_save(g.save_name); }
        }
    } else if (g.mode == MODE_TITLE && g.win && ui_key(K_ESC) && !online_escape() && !ui.typing) g.win = WIN_NONE;
    if (g.mode == MODE_GAME && g.s && me()->life.dead) { if (g.win) app_open(WIN_NONE); g.building = 0; }      /* nothing stays open over the dead */
    settings_apply();
    scene_frame(g.s, alpha, dt);

    if (g.mode == MODE_TITLE) title_draw();
    if (g.mode == MODE_LOADING && online_active()) online_loading();
    else if (g.mode == MODE_LOADING) loading_draw(1 - expf(-maker_time / 2), maker.path[0] ? "Remembering" : maker.map == MAP_DRY ? "Drying the riverbeds, filling the waterholes" : "Drowning the coast, burning the woods");
    if (g.mode == MODE_GAME && g.s) {
        hud_draw(g.s);
        ui_rim(1);
        if (!g.win) unstuck_draw(g.s);
        ui_rim(0);
        game_windows(g.s);
        ui_rim(1);
        online_hud(g.s);
        ui_rim(0);
        if (g.s && me()->life.dead) dead_draw(g.s);
        else if (g.s && g.won > 0) won_draw(g.s);
    }
    static window shown;
    if (shown != g.win) {
        if (shown == WIN_CRAFT || shown == WIN_STATION) craft_closed();
        slots_forget();
        if (g.win == WIN_RESEARCH && g.mode == MODE_GAME && g.s) research_opened();
        shown = g.win;
    }
    if (g.stat) timings(f);
    if (g.console) console_draw();
    ui_end(free_mouse() && !g.headless);
    eng_mouse_capture(!free_mouse());
    if (next_shot[0]) { static char path[512]; memcpy(path, next_shot, sizeof path); eng_screenshot(path); next_shot[0] = 0; }

    if (record) record_step();
    if (set.fps_cap > 0 && !g.headless) {
        static u64 last;
        const u64 step = (u64)(1e9 / (double)set.fps_cap), now = eng_time_ns();
        if (last + step > now) { const struct timespec t = { 0, (long)(last + step - now) }; nanosleep(&t, 0); last += step; } else last = now;
    }
}

/* --- paths and arguments --- */
static void make_dirs(const char *path) {
    char p[560];
    snprintf(p, sizeof p, "%s", path);
    for (char *q = p + 1; *q; q++) if (*q == '/') { *q = 0; (void)mkdir(p, 0755); *q = '/'; }
    (void)mkdir(p, 0755);
}
static void user_dir(char *out, size_t size, const char *env, const char *fallback) {
    const char *base = getenv(env), *home = getenv("HOME");
    if (base && base[0] == '/') snprintf(out, size, "%s/asm-surv", base);
    else snprintf(out, size, "%s/%s/asm-surv", home ? home : ".", fallback);
    make_dirs(out);
}
static int find_data(const char *given) {
    char exe[400] = "", tries[4][512];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[n > 0 ? n : 0] = 0;
    char *slash = strrchr(exe, '/');
    if (slash) *slash = 0;
    snprintf(tries[0], sizeof tries[0], "%s", given ? given : "");
    snprintf(tries[1], sizeof tries[1], "%s/..", exe);         /* build/asm-surv in the source tree */
    snprintf(tries[2], sizeof tries[2], "%s/../share/asm-surv", exe);
    snprintf(tries[3], sizeof tries[3], ".");
    for (int i = given ? 0 : 1; i < (given ? 1 : 4); i++) {
        char probe[600]; int found = 0;
        for (int k = 0; k < 2 && !found; k++) {                 /* the source tree keeps it in common/ */
            snprintf(app_data_dir, sizeof app_data_dir, "%.480s/%sdata", tries[i], k ? "common/" : "");
            snprintf(probe, sizeof probe, "%s/items.def", app_data_dir);
            found = !access(probe, R_OK);
        }
        if (!found) continue;
        snprintf(sound_dir, sizeof sound_dir, "%s/build/assets/sounds", tries[i]);
        if (access(sound_dir, R_OK)) snprintf(sound_dir, sizeof sound_dir, "%s/sounds", tries[i]);
        snprintf(pak_path, sizeof pak_path, "%s/build/assets/game.pak", tries[i]);
        if (access(pak_path, R_OK)) snprintf(pak_path, sizeof pak_path, "%s/game.pak", tries[i]);
        return 0;
    }
    return -1;
}

static void usage(void) {
    puts("asm-surv [options]\n"
         "  --data DIR       folder holding data/, game.pak and sounds/\n"
         "  --seed N         start a new game right away\n"
         "  --map NAME       with --seed or --host: dry (the default) or region, the five lands of before\n"
         "  --gen N          with --seed: 0 makes the ground of versions before 0.5, 1 (the default) has more hills and caves\n"
         "  --connect ADDR   join the world on that server (name or address, with :port if it is not the usual one)\n"
         "  --host           open the world of --seed to others and play in it\n"
         "  --port N         with --host or --connect: the UDP port\n"
         "  --name TEXT      what others call you\n"
         "  --key FILE       who you are to servers (default: a key in the data folder)\n"
         "  --load NAME      load a save right away\n"
         "  --exec FILE      run console commands, also understands `wait <frames>`, `ready` and `measure <frames> [name]`\n"
         "  --shot FILE      with --exec: save the last frame, then quit\n"
         "  --bench          measure every preset, then quit\n"
         "  --headless       no window, sound or saves\n"
         "  --test-cave      new worlds get a cave to try things on, see the cave command\n"
         "  --record FILE    with --headless: write the sound to a WAV file\n"
         "  --size W H       window or headless size\n"
         "  --validate       Vulkan validation layer");
}

int main(int argc, char **argv) {
    const char *data = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--data") && v) data = argv[++i];
        else if (!strcmp(a, "--seed") && v) { start_seed = strtoull(argv[++i], 0, 10); start_seed_given = 1; }
        else if (!strcmp(a, "--map") && v) {
            int m = 0;
            while (m < MAP_COUNT && strcmp(v, map_ids[m])) m++;
            if (m == MAP_COUNT) { fprintf(stderr, "asm-surv: --map is dry or region\n"); return 1; }
            start_map = (world_map)m; i++;
        }
        else if (!strcmp(a, "--gen") && v) start_gen = clampi(atoi(argv[++i]), 0, WORLD_GEN);
        else if (!strcmp(a, "--load") && v) start_load = argv[++i];
        else if (!strcmp(a, "--connect") && v) net.address = argv[++i];
        else if (!strcmp(a, "--host")) net.host = 1;
        else if (!strcmp(a, "--port") && v) net.port = atoi(argv[++i]);
        else if (!strcmp(a, "--name") && v) net.name = argv[++i];
        else if (!strcmp(a, "--key") && v) net.key = argv[++i];
        else if (!strcmp(a, "--exec") && v) script_path = argv[++i];
        else if (!strcmp(a, "--shot") && v) shot_path = argv[++i];
        else if (!strcmp(a, "--size") && i + 2 < argc) { width = clampi(atoi(argv[i + 1]), 320, 8192); height = clampi(atoi(argv[i + 2]), 200, 8192); i += 2; }
        else if (!strcmp(a, "--record") && v) record_path = argv[++i];
        else if (!strcmp(a, "--bench")) bench = 1;
        else if (!strcmp(a, "--headless")) g.headless = settings_headless = 1;
        else if (!strcmp(a, "--test-cave")) test_cave = 1;
        else if (!strcmp(a, "--validate")) validate = 1;
        else { usage(); return strcmp(a, "--help") != 0; }
    }
    if (record_path && !g.headless) { fputs("asm-surv: --record needs --headless\n", stderr); return 1; }
    if (shot_path && !script_path) { fputs("asm-surv: --shot needs --exec\n", stderr); return 1; }
    if (find_data(data)) { fprintf(stderr, "asm-surv: data/items.def not found, use --data\n"); return 1; }
    if (content_load(&g.c, app_data_dir)) { fprintf(stderr, "asm-surv: %s\n", g.c.error); return 1; }
    char config_dir[512];
    user_dir(config_dir, sizeof config_dir, "XDG_CONFIG_HOME", ".config");
    user_dir(save_dir, sizeof save_dir - 8, "XDG_DATA_HOME", ".local/share");
    snprintf(config_path, sizeof config_path, "%s/config.cfg", config_dir);
    snprintf(app_shot_dir, sizeof app_shot_dir, "%s/screenshots", save_dir);
    static char key_path[560], book_path[560];
    snprintf(book_path, sizeof book_path, "%s/multiplayer.cfg", config_dir);
    online_ui_init(book_path, net.name);
    static char lesson_path[560];
    snprintf(lesson_path, sizeof lesson_path, "%s/lessons.txt", config_dir);
    lessons_init(lesson_path);
    snprintf(key_path, sizeof key_path, "%s/identity.key", save_dir);
    if (!net.key && !g.headless) net.key = key_path;
    net.server_name = "asm-surv";
    net.seed = start_seed_given ? start_seed : 1; net.map = start_map;
    strcat(save_dir, "/saves");
    make_dirs(app_shot_dir);
    make_dirs(save_dir);

    console_init();
    log_sink(log_to_console);
    settings_init();
    commands_init();
    if (g.headless || bench) console_cheats(1);
    else if (!access(config_path, R_OK)) console_exec_file(config_path);
    snprintf(g.save_name, sizeof g.save_name, "my shelter");
    quit_after_script = g.headless && script_path;

    const eng_desc desc = {
        .title = "asm-surv", .width = (u32)width, .height = (u32)height,
        .flags = ENG_FX | (g.headless ? ENG_HEADLESS : 0) | (validate ? ENG_VALIDATION : 0),
        .init = on_init, .update = on_update, .shutdown = on_shutdown,
    };
    return eng_run(&desc);
}
