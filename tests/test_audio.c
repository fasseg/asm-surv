/* AUDIO_DUMP=dir also writes every sound as a WAV file, to look at with ffmpeg. */
#include "audio/audio.h"
#include "audio/stream.h"
#include "audio/synth.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

static const char *const needed[] = {
#define STEPS(s) "footstep_" s
    STEPS("sand"), STEPS("dirt"), STEPS("grass"), STEPS("rock"), STEPS("snow"), STEPS("mud"), STEPS("metal"), STEPS("wood"), STEPS("water"),
    "jump", "land", "splash", "swim", "swing", "hit_wood", "hit_stone", "hit_metal", "hit_flesh", "hit_dirt", "hit_plant", "chop", "mine", "tree_fall", "rock_break", "pickup", "drop",
    "craft_loop", "craft_done", "craft_fail", "build_place", "build_place_metal", "build_place_stone", "build_remove", "build_collapse", "door_open", "door_close",
    "door_metal_open", "door_metal_close", "switch", "link", "eat", "drink", "heal", "equip",
    "item_break", "research_done", "skill_up", "ui_open", "ui_close", "ui_click", "ui_hover", "ui_error", "message", "bow_draw", "bow_release", "arrow_hit",
    "shot_pistol", "shot_rifle", "shot_shotgun", "shot_sniper", "dry_fire", "reload", "laser", "plasma", "coilgun", "tesla", "flame_loop", "explosion", "ricochet",
    "wolf_howl", "wolf_growl", "wolf_attack", "wolf_die", "boar_grunt", "boar_attack", "boar_die", "deer_call", "deer_die", "bear_roar", "bear_attack", "bear_die",
    "crawler_hiss", "crawler_attack", "crawler_die", "mutant_moan", "mutant_attack", "mutant_die", "human_shout", "human_attack", "human_die",
    "drone_hum_loop", "drone_alert", "drone_shoot", "drone_die", "turret", "alarm_loop", "raid_horn", "heartbeat", "breath_cold", "cough", "hurt", "death", "geiger",
    "campfire_loop", "forge_loop", "machine_loop", "generator_loop", "wind_turbine_loop", "pump_loop", "electric_hum_loop", "wind_loop", "storm_loop", "rain_loop", "rain_roof_loop",
    "dust_loop", "blizzard_loop", "sea_loop", "night_loop", "day_loop", "marsh_loop", "cave_loop", "thunder", "music_day_loop", "music_night_loop", "music_danger_loop", "music_menu_loop",
};

static double seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }

static void write_wav(const char *path, const void *data, u32 frames, u32 channels, u32 rate) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const u32 bytes = frames * channels * 2, head[11] = { 0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 1 | channels << 16, rate, rate * channels * 2, (channels * 2) | 16 << 16, 0x61746164, bytes };
    fwrite(head, 4, 11, f);
    fwrite(data, 2, (size_t)frames * channels, f);
    fclose(f);
}

static void test_kernels(void) {
    enum { N = 256 };
    static i16 src[2 * (GUARD_BEFORE + 4096 + GUARD_AFTER)];
    rng r = rng_seed(1);
    for (size_t i = 0; i < COUNT(src); i++) src[i] = (i16)rng_u32(&r);
    float worst = 0;
    mix_tables_init();
    for (int round = 0; round < 400; round++) {
        float a[2 * N + 16], b[2 * N + 16];
        const u64 step = (u64)(rng_range(&r, 0.01f, 7.9f) * 0x1p32f), pos = (u64)rng_below(&r, 2000) << 32 | rng_u32(&r);
        const int n = 8 * (1 + (int)rng_below(&r, N / 8));
        mix_resample_mono(a, src + GUARD_BEFORE, pos, step, n, mix_table(step)); mix_ref_resample_mono(b, src + GUARD_BEFORE, pos, step, n, mix_table(step));
        for (int i = 0; i < n; i++) worst = maxf(worst, fabsf(a[i] - b[i]));
        mix_resample_stereo(a, src + 2 * GUARD_BEFORE, pos, step, n, mix_table(step)); mix_ref_resample_stereo(b, src + 2 * GUARD_BEFORE, pos, step, n, mix_table(step));
        for (int i = 0; i < 2 * n; i++) worst = maxf(worst, fabsf(a[i] - b[i]));
        const int ch = 1 + round % 2;
        const float c = rng_f(&r);
        float sa[2] = { 0.1f, -0.2f }, sb[2] = { 0.1f, -0.2f };
        memcpy(b, a, sizeof a);
        mix_lowpass(a, n, ch, c, sa); mix_ref_lowpass(b, n, ch, c, sb);
        for (int i = 0; i < n * ch; i++) worst = maxf(worst, fabsf(a[i] - b[i]));
        worst = maxf(worst, maxf(fabsf(sa[0] - sb[0]), fabsf(sa[1] - sb[1])));
        const float gain[4] = { rng_f(&r), rng_f(&r), 0.001f, -0.002f };
        float oa[2 * N + 2], ob[2 * N + 2];
        for (int i = 0; i < 2 * N + 2; i++) oa[i] = ob[i] = 0.25f;
        if (ch == 1) { mix_add_mono(oa, a, n, gain); mix_ref_add_mono(ob, a, n, gain); } else { mix_add_stereo(oa, a, n, gain); mix_ref_add_stereo(ob, a, n, gain); }
        for (int i = 0; i < 2 * N + 2; i++) worst = maxf(worst, fabsf(oa[i] - ob[i]));
    }
    printf("kernels: largest difference %g\n", (double)worst);
    CHECK(worst < 3e-6f);
    float out[2 * N + 16];
    double t0 = seconds();
    for (int i = 0; i < 20000; i++) mix_resample_mono(out, src + GUARD_BEFORE, 77, 0x110000000ull, N, mix_table(0x110000000ull));
    double t1 = seconds();
    for (int i = 0; i < 20000; i++) mix_ref_resample_mono(out, src + GUARD_BEFORE, 77, 0x110000000ull, N, mix_table(0x110000000ull));
    printf("resampling: asm %.2f ns, C %.2f ns per frame\n", (t1 - t0) / 20000 / N * 1e9, (seconds() - t1) / 20000 / N * 1e9);
}

/* No offset, no clipping, quiet ends, and a seam like any other place in a loop */
static void check_sound(const char *name, const sound_data *s) {
    const u32 n = s->frames, ch = s->channels;
    double sum = 0;
    int clipped = 0;
    for (u32 j = 0; j < n * ch; j++) { sum += s->data[j]; clipped += abs(s->data[j]) >= 32767; }
    if (fabs(sum / n / ch) > 300) { printf("%s has a DC offset of %g\n", name, sum / n / ch); g_fails++; }
    if (clipped > 8) { printf("%s clips %d times\n", name, clipped); g_fails++; }
    if (!(s->gain > 0.001f && s->gain < 1.01f)) { printf("%s gain %g\n", name, (double)s->gain); g_fails++; }
    if (!s->loop) { if (abs(s->data[0]) > 1500 || abs(s->data[(n - 1) * ch]) > 200) { printf("%s starts or ends with a click\n", name); g_fails++; } }
    else for (u32 c = 0; c < ch; c++) { /* the seam's step compared with ordinary steps */
        double steps = 0, largest = 0;
        for (u32 j = 1; j < n; j++) { const double d = abs(s->data[j * ch + c] - s->data[(j - 1) * ch + c]); steps += d * d; largest = fmax(largest, d); }
        const double seam = abs(s->data[c] - s->data[(n - 1) * ch + c]);
        if (seam > 5 * sqrt(steps / n) + 2 && seam > largest * 0.5) { printf("%s: seam step %g, usual %g\n", name, seam, sqrt(steps / n)); g_fails++; }
    }
}

static void test_sounds(void) {
    int total = 0;
    for (int i = 0; i < synth_count(); i++) total += synth_get(i).variants;
    sound_data *all = calloc((size_t)total, sizeof *all);
    const double start = seconds();
    CHECK(!synth_all(all, 0));
    printf("%d sounds in %.2f s\n", total, seconds() - start);
    const char *dump = getenv("AUDIO_DUMP");
    if (dump) mkdir(dump, 0755);
    size_t bytes = 0;
    for (int i = 0, k = 0; i < synth_count(); i++) for (int v = 0; v < synth_get(i).variants; v++, k++) {
        const sound_data *s = &all[k];
        const char *name = synth_get(i).name;
        CHECK(s->data && s->frames > 100);
        if (!s->data) continue;
        const u32 n = s->frames, ch = s->channels;
        bytes += n * ch * 2;
        check_sound(name, s);
        if (dump) {
            char path[512];
            snprintf(path, sizeof path, v ? "%s/%s_%d.wav" : "%s/%s.wav", dump, name, v + 1);
            write_wav(path, s->data, n, ch, s->rate);
        }
    }
    printf("%.1f MB\n", (double)bytes / 1e6);
    for (int i = 0; i < total; i++) free(all[i].mem);
    free(all);
}

static float g_out[2 * 48000];
static void level(int frames, float *left, float *right) {
    audio_render(g_out, frames);
    double l = 0, r = 0;
    for (int i = 0; i < frames; i++) { l += g_out[2 * i] * g_out[2 * i]; r += g_out[2 * i + 1] * g_out[2 * i + 1]; }
    *left = (float)sqrt(l / frames);
    *right = (float)sqrt(r / frames);
}
static float peak(int frames) { float p = 0; for (int i = 0; i < 2 * frames; i++) p = maxf(p, fabsf(g_out[i])); return p; }
/* Lets echoes die away */
static void settle(void) { for (int k = 0; k < 6; k++) audio_render(g_out, 48000); }
/* Largest bend of the curve: smooth sounds have little of it, a click a lot */
static float bend(int frames) { float m = 0; for (int i = 2; i < frames; i++) for (int c = 0; c < 2; c++) m = maxf(m, fabsf(g_out[2 * i + c] - 2 * g_out[2 * i - 2 + c] + g_out[2 * i - 4 + c])); return m; }
/* Energy of the differences: grows with treble */
static float treble(int frames) { double d = 0, e = 1e-12; for (int i = 1; i < frames; i++) { const double x = g_out[2 * i] - g_out[2 * i - 2]; d += x * x; e += g_out[2 * i] * g_out[2 * i]; } return (float)(d / e); }

static void test_mixer(void) {
    CHECK(audio_init_offline(0) == 0);
    for (size_t i = 0; i < COUNT(needed); i++) if (audio_sound(needed[i]) < 0) { printf("missing %s\n", needed[i]); g_fails++; }
    CHECK(audio_sound("nonsense") == -1 && audio_sound("chop_2") >= 0);
    CHECK(audio_play(-1, BUS_SFX, 1, 1) == 0 && audio_play(99999, BUS_SFX, 1, 1) == 0);
    const int rain = audio_sound("rain_loop"), fire = audio_sound("campfire_loop"), shot = audio_sound("shot_rifle"), wind = audio_sound("wind_loop");
    float l, r, l2, r2;
    level(4800, &l, &r); CHECK(l == 0 && r == 0);
    /* Panning: +x is on the right at yaw 0, on the left when looking at +z */
    audio_listener(v3(0, 0, 0), 0);
    u32 v = audio_play_at(fire, BUS_SFX, v3(6, 0, 0), 1, 1, 50);
    CHECK(v != 0);
    level(4800, &l, &r); level(24000, &l, &r); CHECK(r > 2 * l && l > 0);
    audio_listener(v3(0, 0, 0), PI_F);
    level(4800, &l, &r); level(24000, &l, &r); CHECK(l > 2 * r);
    /* Distance: quieter and duller */
    audio_listener(v3(0, 0, 0), 0);
    audio_voice_set(v, v3(0, 0, -3), 1, 1); level(4800, &l, &r); level(48000, &l, &r);
    CHECK(fabsf(l - r) < 0.05f * l);
    const float bright = treble(48000);
    audio_voice_set(v, v3(0, 0, -30), 1, 1); level(4800, &l2, &r2); level(48000, &l2, &r2);
    CHECK(l2 < l * 0.4f && l2 > 0 && treble(48000) < bright * 0.7f);
    audio_voice_set(v, v3(0, 0, 3), 1, 1); level(4800, &l2, &r2); level(48000, &l2, &r2);
    CHECK(treble(48000) < bright * 0.9f);
    audio_voice_set(v, v3(0, 0, -60), 1, 1); settle(); level(4800, &l, &r); CHECK(l < 1e-5f);
    audio_voice_set(v, v3(0, 0, -3), 1, 1); level(4800, &l, &r); level(4800, &l, &r); CHECK(l > 0);
    audio_stop(v, 0.1f); settle(); level(4800, &l, &r); CHECK(l < 1e-5f);
    audio_voice_set(v, v3(0, 0, 0), 1, 1); audio_stop(v, 0); settle(); level(4800, &l, &r); CHECK(l < 1e-5f);
    /* Buses and muffling */
    v = audio_loop(rain, BUS_AMBIENT, 1, 1);
    level(9600, &l, &r); level(48000, &l, &r);
    const float open = treble(48000);
    audio_muffle(1); level(9600, &l2, &r2); level(48000, &l2, &r2); CHECK(treble(48000) < open * 0.1f && l2 < l);
    audio_muffle(0); audio_volume(BUS_AMBIENT, 0); settle(); level(4800, &l, &r); CHECK(l < 1e-5f);
    audio_volume(BUS_AMBIENT, 0.5f); audio_master(0.5f); level(9600, &l2, &r2); CHECK(l2 > 0);
    audio_volume(BUS_AMBIENT, 1); audio_master(1);
    /* A dry sound has no echo in the open, but one in a room */
    float echo[3];
    for (int i = 0; i < 3; i++) {
        const int chop = audio_sound("chop_1");
        audio_stop(v, 0); audio_muffle(i == 2); settle();
        const u32 blow = i ? audio_play_dry(chop, v3(0, 0, -2), 1, 1, 60) : audio_play_at(chop, BUS_SFX, v3(0, 0, -2), 1, 1, 60);
        for (int k = 0; k < 200 && audio_playing(blow); k++) audio_render(g_out, 480);
        CHECK(!audio_playing(blow));
        level(4800, &echo[i], &r);
    }
    printf("echo after a blow: %g, dry %g, dry in a room %g\n", (double)echo[0], (double)echo[1], (double)echo[2]);
    CHECK(echo[0] > 1e-4f && echo[1] < echo[0] * 0.05f && echo[2] > 1e-5f);
    audio_muffle(0); settle();
    /* What hands do does not come back from the hills, a shot does */
    static const struct { const char *name; int answers; } calls[] = { { "pickup", 0 }, { "eat", 0 }, { "reload", 0 }, { "door_open", 0 }, { "swing", 0 }, { "hit_flesh", 0 }, { "shot_pistol", 1 }, { "wolf_howl", 1 } };
    settle();
    for (size_t i = 0; i < COUNT(calls); i++) {
        const u32 call = audio_play_at(audio_sound(calls[i].name), BUS_SFX, v3(0, 0, -2), 1, 1, 60);
        for (int k = 0; k < 1000 && audio_playing(call); k++) audio_render(g_out, 480);
        CHECK(call && !audio_playing(call));
        level(4800, &l, &r);
        if (calls[i].answers ? l < 6e-5f : l > 4e-5f) { printf("%s echoes at %g\n", calls[i].name, (double)l); g_fails++; }
        settle();
    }
    v = audio_loop(rain, BUS_AMBIENT, 1, 1);
    /* No clicks when a loop starts, changes volume or stops */
    audio_stop(v, 0.2f); level(48000, &l, &r);
    v = audio_loop(wind, BUS_AMBIENT, 1, 1);
    float jump = 0;
    for (int k = 0; k < 10; k++) { audio_voice_set(v, v3(0, 0, 0), k % 2 ? 0.1f : 1, 1); if (k == 8) audio_stop(v, 0); audio_render(g_out, 4800); for (int i = 1; i < 4800; i++) jump = maxf(jump, fabsf(g_out[2 * i] - g_out[2 * i - 2])); }
    printf("largest step while switching: %g\n", (double)jump);
    CHECK(jump < 0.05f);
    /* The limiter holds, music survives a flood of effects */
    const u32 song = audio_loop(audio_sound("music_menu_loop"), BUS_MUSIC, 1, 1);
    for (int i = 0; i < 300; i++) audio_play(shot, BUS_SFX, 1, 0.9f + 0.001f * (float)i);
    level(48000, &l, &r);
    printf("300 shots: peak %g\n", (double)peak(48000));
    printf("level %g\n", (double)l);
    CHECK(peak(48000) <= 0.99f && l > 0.05f);
    for (int k = 0; k < 6; k++) audio_render(g_out, 48000);
    level(48000, &l, &r); CHECK(l > 0.001f);
    CHECK(audio_playing(song));
    audio_stop(song, 0); settle(); level(4800, &l, &r); CHECK(l < 1e-5f && !audio_playing(song));
    /* A full ring loses sounds, but never a stop */
    v = audio_loop(rain, BUS_SFX, 1, 1);
    level(4800, &l, &r); CHECK(l > 0);
    int accepted = 0;
    for (int i = 0; i < 9000; i++) accepted += audio_play(audio_sound("ui_hover"), BUS_UI, 0.1f, 1) != 0;
    CHECK(accepted == 4096);
    audio_stop(v, 0); audio_render(g_out, 48000); audio_listener(v3(0, 0, 0), 0); settle(); level(4800, &l, &r);
    CHECK(l < 1e-5f);
    /* Extreme arguments, odd block sizes */
    rng rnd = rng_seed(3);
    for (int i = 0; i < 3000; i++) {
        const int id = (int)rng_below(&rnd, 200);
        const float pitch = exp2f(rng_range(&rnd, -12, 12)), volume = exp2f(rng_range(&rnd, -8, 6));
        const vec3 p = v3(rng_range(&rnd, -1e4f, 1e4f), 0, rng_range(&rnd, -50, 50));
        const u32 h = i % 3 ? audio_play_at(id, (audio_bus)(i % 4), p, volume, pitch, rng_range(&rnd, 0, 2e4f)) : audio_loop(id, BUS_SFX, volume, pitch);
        if (i % 5 == 0) audio_voice_set(h, p, volume, pitch);
        if (i % 2) audio_stop(h, rng_range(&rnd, -1, 1));
        const int n = 1 + (int)rng_below(&rnd, 700);
        audio_render(g_out, n);
        for (int j = 0; j < 2 * n; j++) if (!(fabsf(g_out[j]) <= 1)) { CHECK(!"finite and within range"); i = 3000; break; }
    }
    audio_voice_set(1, v3(NAN, 0, 0), NAN, NAN);
    /* Cost of a full mix */
    for (int i = 0; i < 64; i++) audio_play_at(fire, BUS_SFX, v3((float)i, 0, 5), 0.1f, 1.1f, 100);
    audio_render(g_out, 480);
    const double t = seconds();
    for (int i = 0; i < 5; i++) audio_render(g_out, 48000);
    printf("64 voices use %.2f %% of real time\n", (seconds() - t) / 5 * 100);
    audio_shutdown();
    CHECK(audio_sound("chop") == -1 && audio_play(0, BUS_SFX, 1, 1) == 0);
}

static void test_files(void) {
    mkdir("build/tests/sounds", 0755);
    static i16 tone[2 * 4410];
    for (int i = 0; i < 4410; i++) tone[2 * i] = tone[2 * i + 1] = (i16)(16384 * sinf((float)i * 2 * PI_F * 441 / 44100));
    write_wav("build/tests/sounds/chop.wav", tone, 4410, 2, 44100);
    write_wav("build/tests/sounds/custom_1.wav", tone, 2000, 2, 44100);
    write_wav("build/tests/sounds/custom_2.wav", tone, 2000, 1, 22050);
    FILE *f = fopen("build/tests/sounds/broken.wav", "wb");
    if (f) { fputs("RIFF____WAVEfmt \xff\xff\xff\xff", f); fclose(f); }
    CHECK(audio_init_offline("build/tests/sounds") == 0);
    CHECK(audio_sound("chop") >= 0 && audio_sound("chop_1") == -1 && audio_sound("custom") >= 0 && audio_sound("custom_2") >= 0 && audio_sound("broken") == -1 && audio_sound("mine") >= 0);
    float l, r;
    audio_play(audio_sound("chop"), BUS_UI, 0.1f, 1); /* quiet enough for the compressor */
    level(256, &l, &r); level(3000, &l, &r); CHECK(fabsf(l - 0.125f * 0.7071f) < 0.004f);
    /* Of six variants, told apart by how loud they are, none comes again within three */
    for (int i = 0; i < 6; i++) {
        char path[64];
        static i16 soft[4410];
        for (int k = 0; k < 4410; k++) soft[k] = (i16)(tone[2 * k] >> (i + 1));
        snprintf(path, sizeof path, "build/tests/sounds/pick_%d.wav", i + 1);
        write_wav(path, soft, 4410, 1, 48000);
    }
    audio_shutdown();
    CHECK(audio_init_offline("build/tests/sounds") == 0);
    int before[3] = { -1, -1, -1 }, seen = 0;
    for (int i = 0; i < 200; i++) {
        const u32 one = audio_play(audio_sound("pick"), BUS_UI, 0.2f, 1);
        level(256, &l, &r); level(2000, &l, &r);
        while (audio_playing(one)) audio_render(g_out, 480);
        const int which = (int)roundf(-log2f(maxf(l * 1.41f, 1e-9f)));
        if (which == before[0] || which == before[1] || which == before[2]) { printf("variant %d again, after %d %d %d (%g)\n", which, before[0], before[1], before[2], (double)l); g_fails++; }
        before[2] = before[1]; before[1] = before[0]; before[0] = which;
        seen |= 1 << (which & 31);
    }
    CHECK(__builtin_popcount((unsigned)seen) == 6);
    /* Damaged files must not crash the loader */
    u8 file[600];
    f = fopen("build/tests/sounds/custom_1.wav", "rb");
    const size_t n = f ? fread(file, 1, sizeof file, f) : 0;
    if (f) fclose(f);
    rng rnd = rng_seed(9);
    for (int i = 0; i < 1500 && n == sizeof file; i++) {
        u8 bad[600];
        memcpy(bad, file, n);
        for (u32 k = rng_below(&rnd, 4); k < 5; k++) bad[rng_below(&rnd, 48)] = (u8)rng_u32(&rnd);
        f = fopen("build/tests/bad.wav", "wb");
        if (!f) break;
        fwrite(bad, 1, rng_below(&rnd, 601), f);
        fclose(f);
        sound_data s;
        if (!sound_load_wav(&s, "build/tests/bad.wav", i % 2)) free(s.mem);
    }
    audio_shutdown();
}

/* A pure tone shows every step: nothing the mixer does may bend it more than its fades have to */
static void test_clicks(void) {
    static i16 tone[48000];
    for (int i = 0; i < 48000; i++) tone[i] = (i16)(16384 * sin(i * 2 * M_PI * 200 / 48000));
    write_wav("build/tests/sounds/tone_loop.wav", tone, 48000, 1, 48000);
    CHECK(audio_init_offline("build/tests/sounds") == 0);
    const int id = audio_sound("tone");
    CHECK(id >= 0 && id == audio_sound("tone_loop"));
    audio_listener(v3(0, 0, 0), 0);
    float worst[7] = { 0 };
    enum { STEADY, START, SEAM, MOVE, MUFFLE, STOP, STEAL };
    for (int round = 0; round < 12; round++) {
        const float pitch = 1 + 0.07f * (float)round;
        audio_render(g_out, 4800 + 37 * round);
        const u32 v = audio_play_at(id, BUS_AMBIENT, v3(2, 0, -2), 0.3f, pitch, 60);
        audio_render(g_out, 12000); worst[START] = maxf(worst[START], bend(12000));
        audio_render(g_out, 9000); worst[STEADY] = maxf(worst[STEADY], bend(9000));
        audio_render(g_out, 48000); worst[SEAM] = maxf(worst[SEAM], bend(48000));
        for (int k = 0; k < 6; k++) {
            audio_voice_set(v, k % 2 ? v3(-3, 0, 1) : v3(20, 0, 15), k % 2 ? 0.3f : 0.05f, pitch);
            audio_render(g_out, 6000); worst[MOVE] = maxf(worst[MOVE], bend(6000));
        }
        audio_muffle(1); audio_render(g_out, 9000); worst[MUFFLE] = maxf(worst[MUFFLE], bend(9000));
        audio_muffle(0); audio_render(g_out, 9000); worst[MUFFLE] = maxf(worst[MUFFLE], bend(9000));
        audio_stop(v, 0); audio_render(g_out, 9000); worst[STOP] = maxf(worst[STOP], bend(9000));
        CHECK(!audio_playing(v));
    }
    settle();
    for (int i = 0; i < 64; i++) audio_loop(id, BUS_MUSIC, 0.004f, 1);
    audio_render(g_out, 24000);
    for (int i = 0; i < 40; i++) { audio_loop(id, BUS_MUSIC, 0.3f / 64, 1.02f); audio_render(g_out, 1000); worst[STEAL] = maxf(worst[STEAL], bend(1000)); }
    printf("bend of a tone: steady %.5f start %.5f seam %.5f move %.5f muffle %.5f stop %.5f steal %.5f\n", (double)worst[0], (double)worst[1], (double)worst[2], (double)worst[3], (double)worst[4], (double)worst[5], (double)worst[6]);
    for (int i = 0; i < 7; i++) CHECK(worst[i] < 0.005f);
    audio_shutdown();
}

/* The recordings, once "make assets" has built them */
static void test_recordings(void) {
    const char *dir = "build/assets/sounds";
    if (access(dir, R_OK)) { puts("recordings: not built"); return; }
    double t = seconds();
    CHECK(audio_init_offline(dir) == 0);
    printf("recordings load in %.2f s\n", seconds() - t);
    audio_listener(v3(0, 0, 0), 0);
    /* Steps: enough of them, and all in time: the foot is down when the file begins */
    static const char *const grounds[] = { "sand", "dirt", "grass", "forest", "rock", "snow", "mud", "gravel", "wood", "metal", "concrete", "composite", "water" }, *const treads[] = { "", "_run", "_soft" };
    for (size_t i = 0; i < COUNT(grounds) * COUNT(treads); i++) {
        int count = 0;
        for (;; count++) {
            char path[256];
            snprintf(path, sizeof path, "%s/footstep_%s%s_%d.wav", dir, grounds[i / COUNT(treads)], treads[i % COUNT(treads)], count + 1);
            sound_data s = { 0 };
            if (access(path, R_OK) || sound_load_wav(&s, path, 0)) break;
            int top = 0, first = 0;
            for (u32 k = 0; k < s.frames; k++) top = maxi(top, abs(s.data[k]));
            while (abs(s.data[first]) < top / 4) first++;
            if (first > (int)s.rate * 45 / 1000 || s.frames > s.rate / 2) { printf("%s begins after %d ms\n", path, first * 1000 / (int)s.rate); g_fails++; }
            free(s.mem);
        }
        if (count < 8) { printf("%d steps of %s%s\n", count, grounds[i / COUNT(treads)], treads[i % COUNT(treads)]); g_fails++; }
    }
    /* What is done all day: several takes, each landing with the blow and not with whatever came before it on the tape */
    static const struct { const char *name; int takes; } blows[] = {
        { "chop", 8 }, { "mine", 8 }, { "hit_wood", 8 }, { "hit_flesh", 8 }, { "hit_dirt", 8 }, { "hit_stone", 6 }, { "hit_metal", 6 }, { "hit_plant", 6 }, { "build_place", 6 }, { "build_place_metal", 5 },
        { "build_place_stone", 5 }, { "shot_pistol", 3 }, { "shot_rifle", 4 }, { "shot_shotgun", 3 }, { "shot_sniper", 3 }, { "turret", 4 }, { "arrow_hit", 5 }, { "dry_fire", 4 }, { "door_close", 4 } };
    for (size_t i = 0; i < COUNT(blows); i++) {
        int count = 0;
        for (;; count++) {
            char path[256];
            snprintf(path, sizeof path, "%s/%s_%d.wav", dir, blows[i].name, count + 1);
            sound_data s = { 0 };
            if (access(path, R_OK) || sound_load_wav(&s, path, 0)) break;
            int top = 0, first = 0;
            for (u32 k = 0; k < s.frames; k++) top = maxi(top, abs(s.data[k]));
            while (abs(s.data[first]) < top / 4) first++;
            if (first > (int)s.rate * 30 / 1000) { printf("%s begins after %d ms\n", path, first * 1000 / (int)s.rate); g_fails++; }
            free(s.mem);
        }
        if (count < blows[i].takes) { printf("%d takes of %s\n", count, blows[i].name); g_fails++; }
    }
    CHECK(audio_sound("step_weight") >= 0 && audio_sound("step_gear") >= 0);
    for (size_t i = 0; i < COUNT(needed); i++) {
        char path[256];
        const int bare = (int)strlen(needed[i]) - (strstr(needed[i], "_loop") ? 5 : 0);
        int found = 0;
        static const char *const ends[] = { ".wav", "_1.wav", "_loop.ogg", ".ogg", "_1.ogg" };
        for (size_t k = 0; k < COUNT(ends); k++) {
            snprintf(path, sizeof path, "%s/%.*s%s", dir, bare, needed[i], ends[k]);
            if (access(path, R_OK)) continue;
            found = 1;
            sound_data s = { 0 };
            if (!strncmp(needed[i], "music_", 6)) CHECK(!stream_probe(&s, path) && s.frames > 60 * s.rate);
            else {
                CHECK(!(strstr(path, ".ogg") ? sound_load_ogg(&s, path, 1) : sound_load_wav(&s, path, 0)) && s.data);
                if (s.data) check_sound(path, &s);
            }
            free(s.mem);
            break;
        }
        if (!found) { printf("no recording for %s\n", needed[i]); g_fails++; }
        const u32 v = audio_play(audio_sound(needed[i]), BUS_SFX, 1, 1);
        float l, r;
        level(48000, &l, &r);
        if (!v || l < 1e-4f || peak(48000) > 0.99f) { printf("%s plays at %g, peak %g\n", needed[i], (double)l, (double)peak(48000)); g_fails++; }
        audio_stop(v, 0);
        level(24000, &l, &r);
        CHECK(!audio_playing(v));
    }
    audio_shutdown();
}

static void test_server(void) {
    /* The real server when there is one, silently */
    if (audio_init(0) == 0) {
        audio_master(0);
        const u32 v = audio_loop(audio_sound("wind_loop"), BUS_AMBIENT, 1, 1);
        CHECK(v != 0);
        for (int i = 0; i < 20; i++) { audio_listener(v3((float)i, 0, 0), 0); audio_play(audio_sound("chop"), BUS_SFX, 1, 1); nanosleep(&(struct timespec){ 0, 10000000 }, 0); }
        audio_shutdown();
        audio_master(1);
        puts("PipeWire server: ok");
    } else puts("PipeWire server: none");
    setenv("PIPEWIRE_RUNTIME_DIR", "/nonexistent", 1);
    setenv("XDG_RUNTIME_DIR", "/nonexistent", 1);
    CHECK(audio_init(0) == -1);
    CHECK(audio_sound("chop") == -1 && audio_play(0, BUS_SFX, 1, 1) == 0 && audio_loop(0, BUS_SFX, 1, 1) == 0);
    audio_stop(1, 0); audio_listener(v3(0, 0, 0), 0); audio_voice_set(1, v3(0, 0, 0), 1, 1); audio_volume(BUS_SFX, 1); audio_muffle(0); audio_shutdown();
}

int main(void) {
    test_kernels();
    test_sounds();
    test_mixer();
    test_files();
    test_clicks();
    test_recordings();
    test_server();
    printf("audio: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
