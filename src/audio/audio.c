/* The main thread sends commands through a ring. Voices belong to the audio thread alone,
 * which never allocates, locks or logs. */
#include "audio/audio.h"
#include "audio/synth.h"
#include <dirent.h>
#include <immintrin.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum { RATE = 48000, VOICES = 64, TAILS = 16, RING = 4096, MAX_SOUNDS = 1024, MAX_DATA = 1024, LATE_STOPS = 256, LOOKAHEAD = 64 };
#define STEAL_FADE 0.005f
#define STALE_NS 250000000ll           /* one-shots older than this are dropped, e.g. after the device was suspended */
#define OPEN_CUTOFF 18000.0f           /* above this no filter runs */

/* --- registry, main thread --- */

typedef struct sound { char name[40]; int first, count, last; } sound;
static sound g_sounds[MAX_SOUNDS]; static int g_sound_count;
static sound_data g_data[MAX_DATA]; static int g_data_count;
static int g_on, g_offline;
static u32 g_next_handle = 1;
static rng g_rng;

/* --- shared --- */

typedef enum op { OP_PLAY, OP_SET, OP_STOP, OP_LISTENER } op;
typedef struct command {
    u8 op, bus, spatial, loop;
    u32 handle;
    const sound_data *snd;
    vec3 pos;
    float volume, pitch, range;        /* range is the fade time for OP_STOP, pitch the yaw for OP_LISTENER */
    i64 time;
} command;
static command g_ring[RING];
static _Atomic u32 g_head, g_tail;     /* written by the main and the audio thread respectively */
static _Atomic float g_bus[BUS_COUNT] = { 1, 1, 1, 1 }, g_master = 1, g_muffle; /* may be set before audio_init */

/* Stops must not get lost, or a loop would play forever */
static struct { u32 handle; float fade; } g_late[LATE_STOPS]; static int g_late_count;

/* --- audio thread --- */

typedef struct voice {
    const sound_data *snd;             /* 0 = free */
    u32 handle;
    u8 bus, spatial, loop, fresh;
    u64 at;
    vec3 pos;
    float volume, pitch, range;
    float fade, fade_step;             /* fade falls by fade_step per block once stopping */
    float left, right, cutoff;         /* as heard in the last block */
    float low[2], low2[2];
} voice;

static struct {
    voice v[VOICES + TAILS];           /* the tails let stolen voices fade out */
    int next_tail;
    vec3 ear; float yaw;
    float block[2 * MIX_BLOCK]; int block_at;
    float delay[2 * LOOKAHEAD]; float limit;
} g_mix;

static i64 now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

/* Louder and longer lasting voices matter more */
static float priority(int bus, int loop, float loudness) { return (bus == BUS_MUSIC ? 8.0f : bus == BUS_UI ? 4.0f : 0) + (loop ? 2.0f : 0) + minf(loudness, 1.5f); }

static float attenuation(float distance, float range) {
    if (distance >= range) return 0;
    const float near = maxf(1, range * 0.06f), x = distance / range, window = 1 - x * x * x * x;
    return near / maxf(distance, near) * window * window;
}

static void start_voice(const command *c) {
    if (!g_offline && !c->loop && now_ns() - c->time > STALE_NS) return;
    float loudness = c->volume;
    if (c->spatial) {
        loudness *= attenuation(v3_dist(c->pos, g_mix.ear), c->range);
        if (loudness <= 0 && !c->loop) return;
    }
    voice *best = 0;
    float lowest = priority(c->bus, c->loop, loudness);
    for (int i = 0; i < VOICES; i++) {
        voice *v = &g_mix.v[i];
        if (!v->snd) { best = v; break; }
        const float p = v->fade_step > 0 ? -1 : priority(v->bus, v->loop, v->fresh ? v->volume : maxf(v->left, v->right) / maxf(v->snd->gain, 1e-6f));
        if (p <= lowest) { lowest = p; best = v; }
    }
    if (!best) return;
    if (best->snd && !best->fresh) {
        voice *tail = &g_mix.v[VOICES + g_mix.next_tail++ % TAILS];
        *tail = *best;
        tail->handle = 0;
        tail->fade_step = maxf(tail->fade_step, tail->fade * MIX_BLOCK / (RATE * STEAL_FADE));
    }
    *best = (voice){ .snd = c->snd, .handle = c->handle, .bus = c->bus, .spatial = c->spatial, .loop = c->loop, .fresh = 1,
                     .pos = c->pos, .volume = c->volume, .pitch = c->pitch, .range = c->range, .fade = 1 };
}

static void run_commands(void) {
    u32 tail = atomic_load_explicit(&g_tail, memory_order_relaxed);
    const u32 head = atomic_load_explicit(&g_head, memory_order_acquire);
    for (; tail != head; tail++) {
        const command *c = &g_ring[tail % RING];
        if (c->op == OP_PLAY) { start_voice(c); continue; }
        if (c->op == OP_LISTENER) { g_mix.ear = c->pos; g_mix.yaw = c->pitch; continue; }
        for (int i = 0; i < VOICES; i++) {
            voice *v = &g_mix.v[i];
            if (!v->snd || v->handle != c->handle) continue;
            if (c->op == OP_SET) { v->pos = c->pos; v->volume = c->volume; v->pitch = c->pitch; }
            else v->fade_step = v->fade * MIX_BLOCK / (RATE * maxf(c->range, STEAL_FADE));
            break;
        }
    }
    atomic_store_explicit(&g_tail, tail, memory_order_release);
}

/* Where the voice should be at the end of this block */
static void aim_voice(const voice *v, float *left, float *right, float *cutoff) {
    float g = v->snd->gain * v->volume * v->fade * atomic_load_explicit(&g_bus[v->bus], memory_order_relaxed)
              * atomic_load_explicit(&g_master, memory_order_relaxed);
    *left = *right = g;
    *cutoff = 20000;
    if (v->spatial) {
        const vec3 d = v3_sub(v->pos, g_mix.ear);
        const float distance = v3_len(d), inv = 1 / maxf(distance, 0.5f);
        const float side = (d.x * cosf(g_mix.yaw) - d.z * sinf(g_mix.yaw)) * inv;
        const float front = (-d.x * sinf(g_mix.yaw) - d.z * cosf(g_mix.yaw)) * inv;
        const float angle = (1 + 0.85f * clampf(side, -1, 1)) * (PI_F / 4);
        g *= attenuation(distance, v->range) * (1 - 0.15f * maxf(-front, 0)) * 1.41421356f;
        *left = g * cosf(angle);
        *right = g * sinf(angle);
        /* Air swallows the highs, and so does the back of the head */
        *cutoff = 20000 * powf(0.09f, minf(distance / v->range, 1)) * (1 - 0.6f * smoothf(0, 1, -front));
    }
    if (v->bus == BUS_AMBIENT) {
        const float m = atomic_load_explicit(&g_muffle, memory_order_relaxed);
        *cutoff *= powf(0.025f, m);
        *left *= 1 - 0.3f * m;
        *right *= 1 - 0.3f * m;
    }
}

static void mix_voice(voice *v, float *out) {
    float buf[2 * (MIX_BLOCK + 8)] __attribute__((aligned(32)));
    const sound_data *snd = v->snd;
    const int ch = snd->channels;
    const int stopping = v->fade_step > 0;
    if (stopping) v->fade = maxf(v->fade - v->fade_step, 0);
    float left, right, cutoff;
    aim_voice(v, &left, &right, &cutoff);
    if (v->fresh) {
        v->left = v->loop ? 0 : left; /* one-shots keep their attack */
        v->right = v->loop ? 0 : right;
        v->cutoff = cutoff;
        v->fresh = 0;
    }
    v->cutoff += (cutoff - v->cutoff) * 0.2f;

    const int silent = v->left + v->right + left + right < 1e-6f;
    const u64 end = (u64)snd->frames << 32;
    const u64 step = (u64)(clampf(v->pitch * (float)snd->rate / RATE, 0.01f, 7.9f) * 0x1p32f);
    int finished = stopping && v->fade <= 0;
    for (int done = 0; done < MIX_BLOCK;) {
        const u64 left_over = (end - v->at + step - 1) / step;
        const int n = left_over < (u64)(MIX_BLOCK - done) ? (int)left_over : MIX_BLOCK - done;
        if (!silent) (ch == 1 ? mix_resample_mono : mix_resample_stereo)(buf + done * ch, snd->data, v->at, step, n);
        v->at += step * (u64)n;
        done += n;
        if (v->at < end) continue;
        if (v->loop) { v->at %= end; continue; }
        memset(buf + done * ch, 0, sizeof(float) * (size_t)((MIX_BLOCK - done) * ch));
        finished = 1;
        break;
    }
    if (!silent) {
        if (v->cutoff < OPEN_CUTOFF) {
            const float coeff = 1 - expf(-2 * PI_F * v->cutoff / RATE);
            mix_lowpass(buf, MIX_BLOCK, ch, coeff, v->low);
            mix_lowpass(buf, MIX_BLOCK, ch, coeff, v->low2);
        }
        const float gain[4] = { v->left, v->right, (left - v->left) / MIX_BLOCK, (right - v->right) / MIX_BLOCK };
        (ch == 1 ? mix_add_mono : mix_add_stereo)(out, buf, MIX_BLOCK, gain);
    }
    v->left = left;
    v->right = right;
    if (finished) v->snd = 0;
}

/* Gain that bends a peak into 0.7..0.98 */
static float limit_gain(float peak) { return peak <= 0.7f ? 1 : (0.7f + 0.28f * tanhf((peak - 0.7f) / 0.28f)) / peak; }

/* Delays by LOOKAHEAD frames so that the gain is already down when a peak arrives */
static void limit_block(float *block) {
    for (int at = 0; at < MIX_BLOCK; at += LOOKAHEAD) {
        float *in = block + 2 * at, now = 0, next = 0, gain = g_mix.limit;
        for (int i = 0; i < 2 * LOOKAHEAD; i++) { now = maxf(now, fabsf(g_mix.delay[i])); next = maxf(next, fabsf(in[i])); }
        const float target = minf(minf(limit_gain(now), limit_gain(next)), g_mix.limit + (1 - g_mix.limit) * 0.01f + 1e-5f);
        const float slope = (target - gain) / LOOKAHEAD;
        for (int i = 0; i < LOOKAHEAD; i++) {
            gain += slope;
            for (int c = 0; c < 2; c++) {
                const float x = g_mix.delay[2 * i + c];
                g_mix.delay[2 * i + c] = in[2 * i + c];
                in[2 * i + c] = clampf(x * gain, -1, 1);
            }
        }
        g_mix.limit = target;
    }
}

static void render(float *out, int frames) {
    const u32 csr = _mm_getcsr();
    _mm_setcsr(csr | 0x8040);          /* flush denormals, fading filters are full of them */
    while (frames > 0) {
        if (g_mix.block_at == MIX_BLOCK) {
            run_commands();
            memset(g_mix.block, 0, sizeof g_mix.block);
            for (int i = 0; i < VOICES + TAILS; i++) if (g_mix.v[i].snd) mix_voice(&g_mix.v[i], g_mix.block);
            limit_block(g_mix.block);
            g_mix.block_at = 0;
        }
        const int n = mini(frames, MIX_BLOCK - g_mix.block_at);
        memcpy(out, g_mix.block + 2 * g_mix.block_at, sizeof(float) * 2 * (size_t)n);
        g_mix.block_at += n;
        out += 2 * n;
        frames -= n;
    }
    _mm_setcsr(csr);
}

/* --- PipeWire --- */

static struct pw_thread_loop *g_loop;
static struct pw_stream *g_stream;

static void on_process(void *data) {
    (void)data;
    struct pw_buffer *b = pw_stream_dequeue_buffer(g_stream);
    if (!b) return;
    struct spa_data *d = &b->buffer->datas[0];
    if (d->data) {
        u32 frames = d->maxsize / 8;
        if (b->requested && b->requested < frames) frames = (u32)b->requested;
        render(d->data, (int)frames);
        d->chunk->offset = 0;
        d->chunk->stride = 8;
        d->chunk->size = frames * 8;
    }
    pw_stream_queue_buffer(g_stream, b);
}
static const struct pw_stream_events g_events = { PW_VERSION_STREAM_EVENTS, .process = on_process };

static void close_stream(void) {
    if (g_loop) pw_thread_loop_stop(g_loop);
    if (g_stream) pw_stream_destroy(g_stream);
    if (g_loop) pw_thread_loop_destroy(g_loop);
    g_stream = 0;
    g_loop = 0;
    pw_deinit();
}

static int open_stream(void) {
    pw_init(0, 0);
    g_loop = pw_thread_loop_new("audio", 0);
    if (!g_loop) { close_stream(); return -1; }
    g_stream = pw_stream_new_simple(pw_thread_loop_get_loop(g_loop), "asm-surv",
        pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback", PW_KEY_MEDIA_ROLE, "Game", PW_KEY_NODE_LATENCY, "512/48000", NULL),
        &g_events, 0);
    u8 pod[1024];
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof pod);
    const struct spa_pod *params[1] = { spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat,
        &SPA_AUDIO_INFO_RAW_INIT(.format = SPA_AUDIO_FORMAT_F32, .rate = RATE, .channels = 2, .position = { SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR })) };
    if (!g_stream || pw_stream_connect(g_stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
            PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS, params, 1) < 0
        || pw_thread_loop_start(g_loop) < 0) { close_stream(); return -1; }
    return 0;
}

/* --- setup --- */

static int find_sound(const char *name) {
    for (int i = 0; i < g_sound_count; i++) if (!strcmp(g_sounds[i].name, name)) return i;
    return -1;
}

static void add_sound(const char *name, int first, int count) {
    int i = find_sound(name);
    if (i < 0) {
        if (g_sound_count == MAX_SOUNDS || strlen(name) >= sizeof g_sounds[0].name) return;
        i = g_sound_count++;
        strcpy(g_sounds[i].name, name);
    }
    g_sounds[i].first = first;
    g_sounds[i].count = count;
    g_sounds[i].last = -1;
}

static int is_loop(const char *name) { return strstr(name, "_loop") != 0; }

/* "step_2" belongs to "step": returns the length of the base name, 0 without a number */
static size_t variant_base(const char *name) {
    size_t n = strlen(name);
    while (n && name[n - 1] >= '0' && name[n - 1] <= '9') n--;
    return n > 1 && name[n] && name[n - 1] == '_' ? n - 1 : 0;
}

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

/* Files win over synthesis. Returns nothing: a broken file only costs a log line. */
static void load_files(const char *dir) {
    enum { MAX_FILES = 512 };
    DIR *d = dir ? opendir(dir) : 0;
    if (!d) return;
    char (*names)[40] = calloc(MAX_FILES, sizeof *names);
    int count = 0;
    for (struct dirent *e; names && count < MAX_FILES && (e = readdir(d));) {
        const size_t n = strlen(e->d_name);
        if (n < 5 || n - 4 >= sizeof names[0] || strcmp(e->d_name + n - 4, ".wav")) continue;
        memcpy(names[count++], e->d_name, n - 4);
    }
    closedir(d);
    if (names) qsort(names, (size_t)count, sizeof *names, by_name); /* variants end up side by side */
    for (int i = 0; i < count && g_data_count < MAX_DATA; i++) {
        char path[4096];
        snprintf(path, sizeof path, "%s/%s.wav", dir, names[i]);
        if (sound_load_wav(&g_data[g_data_count], path, is_loop(names[i]))) { log_msg("audio: can't use %s", path); continue; }
        const int first = g_data_count++;
        add_sound(names[i], first, 1);
        const size_t base = variant_base(names[i]);
        if (!base) continue;
        char group[40];
        memcpy(group, names[i], base);
        group[base] = 0;
        const int g = find_sound(group);
        /* The first numbered file replaces the synthesised group, the next ones extend it */
        if (g >= 0 && i > 0 && variant_base(names[i - 1]) == base && !memcmp(names[i - 1], names[i], base)
            && g_sounds[g].first + g_sounds[g].count == first) g_sounds[g].count++;
        else add_sound(group, first, 1);
    }
    free(names);
}

static int file_exists(const char *dir, const char *name, const char *suffix) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s%s.wav", dir, name, suffix);
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != 0;
}

static void free_sounds(void) {
    for (int i = 0; i < MAX_DATA; i++) free(g_data[i].mem);
    memset(g_data, 0, sizeof g_data);
    g_data_count = g_sound_count = 0;
}

static int make_sounds(const char *dir) {
    const int n = synth_count();
    u8 skip[MAX_SOUNDS] = { 0 };
    for (int i = 0; i < n; i++) {
        const synth_info info = synth_get(i);
        skip[i] = dir && (file_exists(dir, info.name, "") || file_exists(dir, info.name, "_1"));
    }
    if (synth_all(g_data, skip)) return -1;
    for (int i = 0; i < n; i++) {
        const synth_info info = synth_get(i);
        if (g_data[g_data_count].data) {
            add_sound(info.name, g_data_count, info.variants);
            for (int k = 0; info.variants > 1 && k < info.variants; k++) {
                char name[48];
                snprintf(name, sizeof name, "%s_%d", info.name, k + 1);
                add_sound(name, g_data_count + k, 1);
            }
        }
        g_data_count += info.variants;
    }
    load_files(dir);
    return 0;
}

static void reset(int offline) {
    memset(&g_mix, 0, sizeof g_mix);
    g_mix.block_at = MIX_BLOCK;
    g_mix.limit = 1;
    atomic_store(&g_head, 0);
    atomic_store(&g_tail, 0);
    g_late_count = 0;
    g_offline = offline;
    g_rng = rng_seed(7);
}

int audio_init_offline(const char *sound_dir) {
    audio_shutdown();
    reset(1);
    if (make_sounds(sound_dir)) { free_sounds(); return -1; }
    g_on = 1;
    return 0;
}

int audio_init(const char *sound_dir) {
    audio_shutdown();
    reset(0);
    /* Connects first: without a server there is no need to compute sounds */
    if (open_stream()) { log_msg("audio: no PipeWire server, playing without sound"); return -1; }
    if (make_sounds(sound_dir)) { close_stream(); free_sounds(); return -1; }
    g_on = 1;
    return 0;
}

void audio_shutdown(void) {
    if (g_stream) close_stream();
    g_on = 0;
    free_sounds();
}

/* --- main thread calls --- */

static int push(const command *c) {
    const u32 head = atomic_load_explicit(&g_head, memory_order_relaxed);
    if (head - atomic_load_explicit(&g_tail, memory_order_acquire) >= RING) return 0;
    g_ring[head % RING] = *c;
    atomic_store_explicit(&g_head, head + 1, memory_order_release);
    return 1;
}

static int post(const command *c) {
    while (g_late_count) {
        const command stop = { .op = OP_STOP, .handle = g_late[g_late_count - 1].handle, .range = g_late[g_late_count - 1].fade };
        if (!push(&stop)) return 0;
        g_late_count--;
    }
    return push(c);
}

int audio_sound(const char *name) { return g_on ? find_sound(name) : -1; }

static u32 play(int id, audio_bus bus, int spatial, int loop, vec3 pos, float volume, float pitch, float range) {
    if (!g_on || id < 0 || id >= g_sound_count || (u32)bus >= BUS_COUNT || !(volume >= 0) || !(pitch > 0)) return 0;
    sound *s = &g_sounds[id];
    int k = (int)rng_below(&g_rng, (u32)s->count);
    if (k == s->last) k = (k + 1) % s->count;
    s->last = k;
    const sound_data *snd = &g_data[s->first + k];
    const command c = { .op = OP_PLAY, .bus = (u8)bus, .spatial = (u8)spatial, .loop = (u8)(loop || snd->loop), .handle = g_next_handle, .snd = snd,
                        .pos = pos, .volume = volume, .pitch = pitch, .range = maxf(range, 1), .time = g_offline ? 0 : now_ns() };
    if (!post(&c)) return 0;
    if (++g_next_handle == 0) g_next_handle = 1;
    return c.handle;
}

u32 audio_play(int id, audio_bus bus, float volume, float pitch) { return play(id, bus, 0, 0, v3(0, 0, 0), volume, pitch, 1); }
u32 audio_play_at(int id, audio_bus bus, vec3 pos, float volume, float pitch, float range) { return play(id, bus, 1, 0, pos, volume, pitch, range); }
u32 audio_loop(int id, audio_bus bus, float volume, float pitch) { return play(id, bus, 0, 1, v3(0, 0, 0), volume, pitch, 1); }

void audio_voice_set(u32 handle, vec3 pos, float volume, float pitch) {
    if (!g_on || !handle || !(volume >= 0) || !(pitch > 0)) return;
    post(&(command){ .op = OP_SET, .handle = handle, .pos = pos, .volume = volume, .pitch = pitch });
}
void audio_stop(u32 handle, float fade_seconds) {
    if (!g_on || !handle) return;
    if (post(&(command){ .op = OP_STOP, .handle = handle, .range = fade_seconds })) return;
    if (g_late_count == LATE_STOPS) return;
    g_late[g_late_count].handle = handle;
    g_late[g_late_count++].fade = fade_seconds;
}
void audio_listener(vec3 pos, float yaw) { if (g_on) post(&(command){ .op = OP_LISTENER, .pos = pos, .pitch = yaw }); }
void audio_volume(audio_bus bus, float volume) { if ((u32)bus < BUS_COUNT) atomic_store_explicit(&g_bus[bus], clampf(volume, 0, 4), memory_order_relaxed); }
void audio_master(float volume) { atomic_store_explicit(&g_master, clampf(volume, 0, 4), memory_order_relaxed); }
void audio_muffle(float amount) { atomic_store_explicit(&g_muffle, clampf(amount, 0, 1), memory_order_relaxed); }
void audio_render(float *out, int frames) {
    if (g_on && g_offline) render(out, frames);
    else memset(out, 0, sizeof(float) * 2 * (size_t)maxi(frames, 0));
}
