/* The main thread sends commands through a ring. Voices belong to the audio thread alone,
 * which never allocates, locks or logs. */
#include "audio/audio.h"
#include "audio/reverb.h"
#include "audio/stream.h"
#include "audio/synth.h"
#include <dirent.h>
#include <immintrin.h>
#include <pipewire/pipewire.h>
#include <pthread.h>
#include <spa/param/audio/format-utils.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

enum { RATE = 48000, VOICES = 64, TAILS = 16, RING = 4096, MAX_SOUNDS = 2048, MAX_DATA = 2048, LATE_STOPS = 256 };
#define STEAL_FADE 0.03f
#define LOOP_FADE 0.08f                 /* loops fade in, one-shots keep their attack */
#define GLIDE 0.25f                     /* how far gains move to their target per block: about 20 ms */
#define STALE_NS 250000000ll           /* one-shots older than this are dropped, e.g. after the device was suspended */
#define MAKEUP 2.5f                    /* recordings are cut with headroom and the sliders take more: 8 dB back, peaks go to the compressor */
#define OPEN_CUTOFF 20000.0f           /* from here the filter passes everything */

/* --- registry, main thread --- */

typedef struct sound { char name[40]; int first, count; float echo; u8 recent[6]; } sound;   /* recent: its last variants, the newest first */
static sound g_sounds[MAX_SOUNDS]; static int g_sound_count;
static sound_data g_data[MAX_DATA]; static int g_data_count;
static char g_paths[MAX_DATA][160];     /* of what is streamed, relative to the sound folder */
static char g_dir[384];
static int g_on, g_offline;
static u32 g_next_handle = 1;
static rng g_rng;

/* --- shared --- */

typedef enum op { OP_PLAY, OP_SET, OP_STOP, OP_LISTENER } op;
typedef struct command {
    u8 op, bus, spatial, loop;
    u32 handle;
    const sound_data *snd;
    stream *file;
    vec3 pos;
    float echo;
    float volume, pitch, range;        /* range is the fade time for OP_STOP, pitch the yaw for OP_LISTENER */
    i64 time;
} command;
static command g_ring[RING];
static _Atomic u32 g_head, g_tail;     /* written by the main and the audio thread respectively */
static _Atomic float g_bus[BUS_COUNT] = { 1, 1, 1, 1 }, g_master = 1, g_muffle; /* may be set before audio_init */

static _Atomic u32 g_live[VOICES], g_started;  /* handles that sound, and the last one that began */

/* Stops must not get lost, or a loop would play forever */
static struct { u32 handle; float fade; } g_late[LATE_STOPS]; static int g_late_count;

/* --- audio thread --- */

typedef struct voice {
    const sound_data *snd;             /* 0 = free */
    stream *file;                      /* when it comes from disk */
    u32 handle;
    u8 bus, spatial, loop, fresh;
    float echo;                        /* how much of it the open land answers; a room always answers */
    u64 at;
    vec3 pos;
    float volume, pitch, range;
    float fade, fade_step;             /* fade falls by fade_step per block once stopping */
    float rise, ready;                 /* the start of a loop, and whether the disk keeps up */
    float left, right, wet, cutoff;    /* as heard in the last block, without the fades */
    float low[2], low2[2];
} voice;

static struct {
    voice v[VOICES + TAILS];           /* the tails let stolen voices fade out */
    int next_tail;
    u32 started;
    vec3 ear; float yaw;
    float block[2 * MIX_BLOCK], send[2 * MIX_BLOCK]; int block_at;
    float delay[2 * MIX_BLOCK]; float limit, squeeze, excess;
} g_mix;
static reverb g_reverb;

static void end_voice(voice *v) {
    if (v->file) atomic_store_explicit(&v->file->state, STREAM_DROPPED, memory_order_release);
    v->file = 0;
    v->snd = 0;
}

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

static int start_voice(const command *c) {
    if (!g_offline && !c->loop && !c->file && now_ns() - c->time > STALE_NS) return 0;
    float loudness = c->volume;
    if (c->spatial) {
        loudness *= attenuation(v3_dist(c->pos, g_mix.ear), c->range);
        if (loudness <= 0 && !c->loop) return 0;
    }
    voice *best = 0;
    float lowest = priority(c->bus, c->loop, loudness);
    for (int i = 0; i < VOICES; i++) {
        voice *v = &g_mix.v[i];
        if (!v->snd) { best = v; break; }
        const float p = v->fade_step > 0 ? -1 : priority(v->bus, v->loop, v->fresh ? v->volume : maxf(v->left, v->right) / maxf(v->snd->gain, 1e-6f));
        if (p <= lowest) { lowest = p; best = v; }
    }
    if (!best) return 0;
    if (best->snd && best->fresh) end_voice(best);
    if (best->snd) {
        voice *tail = &g_mix.v[VOICES + g_mix.next_tail++ % TAILS];
        end_voice(tail);
        *tail = *best;
        tail->handle = 0;
        tail->fade_step = maxf(tail->fade_step, tail->fade * MIX_BLOCK / (RATE * STEAL_FADE));
    }
    *best = (voice){ .snd = c->snd, .file = c->file, .handle = c->handle, .bus = c->bus, .spatial = c->spatial, .loop = c->loop, .fresh = 1, .echo = c->echo,
                     .pos = c->pos, .volume = c->volume, .pitch = c->pitch, .range = c->range, .fade = 1, .rise = c->loop ? 0 : 1 };
    return 1;
}

static void run_commands(void) {
    u32 tail = atomic_load_explicit(&g_tail, memory_order_relaxed);
    const u32 head = atomic_load_explicit(&g_head, memory_order_acquire);
    for (; tail != head; tail++) {
        const command *c = &g_ring[tail % RING];
        if (c->op == OP_PLAY) {
            if (!start_voice(c) && c->file) atomic_store_explicit(&c->file->state, STREAM_DROPPED, memory_order_release);
            g_mix.started = c->handle;
            continue;
        }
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

/* Where the voice is heading, without its fades. wet goes to the reverb. */
static void aim_voice(const voice *v, float *left, float *right, float *wet, float *cutoff) {
    float g = v->snd->gain * v->volume * atomic_load_explicit(&g_bus[v->bus], memory_order_relaxed)
              * atomic_load_explicit(&g_master, memory_order_relaxed);
    *left = *right = g;
    *wet = v->bus == BUS_SFX ? 0.3f : 0;
    *cutoff = OPEN_CUTOFF;
    if (v->spatial) {
        const vec3 d = v3_sub(v->pos, g_mix.ear);
        const float distance = v3_len(d), inv = 1 / maxf(distance, 0.5f);
        const float side = (d.x * cosf(g_mix.yaw) - d.z * sinf(g_mix.yaw)) * inv;
        const float front = (-d.x * sinf(g_mix.yaw) - d.z * cosf(g_mix.yaw)) * inv;
        const float angle = (1 + 0.85f * clampf(side, -1, 1)) * (PI_F / 4), near = attenuation(distance, v->range);
        g *= near * (1 - 0.15f * maxf(-front, 0)) * 1.41421356f;
        *left = g * cosf(angle);
        *right = g * sinf(angle);
        /* The echo fades slower than the direct sound, so far things sit in the landscape */
        *wet *= minf(1.2f / sqrtf(maxf(near, 0.04f)), 4);
        /* Air swallows the highs, and so does the back of the head */
        *cutoff = OPEN_CUTOFF * powf(0.09f, minf(distance / v->range, 1)) * (1 - 0.6f * smoothf(0, 1, -front));
    }
    *wet *= v->echo + (1 - v->echo) * atomic_load_explicit(&g_muffle, memory_order_relaxed);
    if (v->bus == BUS_AMBIENT) {
        const float m = atomic_load_explicit(&g_muffle, memory_order_relaxed);
        *cutoff *= powf(0.025f, m);
        *left *= 1 - 0.3f * m;
        *right *= 1 - 0.3f * m;
    }
}

static float glide(float from, float to) { return fabsf(to - from) < 5e-4f ? to : from + (to - from) * GLIDE; }

static u64 step_of(const voice *v, float most) { return (u64)(clampf(v->pitch * (float)v->snd->rate / RATE, 0.01f, most) * 0x1p32f); }

/* Resamples one block into buf. Returns 1 when the sound is over. */
static int read_memory(voice *v, float *buf, int silent) {
    const sound_data *snd = v->snd;
    const int ch = snd->channels;
    const u64 end = (u64)snd->frames << 32, step = step_of(v, 7.9f);
    const float *table = mix_table(step);
    for (int done = 0; done < MIX_BLOCK;) {
        const u64 left_over = (end - v->at + step - 1) / step;
        const int n = left_over < (u64)(MIX_BLOCK - done) ? (int)left_over : MIX_BLOCK - done;
        if (!silent) (ch == 1 ? mix_resample_mono : mix_resample_stereo)(buf + done * ch, snd->data, v->at, step, n, table);
        v->at += step * (u64)n;
        done += n;
        if (v->at < end) continue;
        if (v->loop) { v->at %= end; continue; }
        memset(buf + done * ch, 0, sizeof(float) * (size_t)((MIX_BLOCK - done) * ch));
        return 1;
    }
    return 0;
}

static int read_stream(voice *v, float *buf, float *ready) {
    enum { BEFORE = TAPS / 2 - 1, MOST = 2 * MIX_BLOCK + TAPS + 1 };
    i16 part[MOST][2];
    const u64 step = step_of(v, 2);
    const i64 first = (i64)(v->at >> 32);
    /* Ended is looked at first: nothing is written after it */
    const int ended = atomic_load_explicit(&v->file->state, memory_order_acquire) == STREAM_ENDED;
    const int have = stream_copy(v->file, part[0], first - BEFORE, MOST) - BEFORE;
    const int plenty = have > 8 * MIX_BLOCK || (ended && have > 0);
    *ready = plenty;
    if (!plenty && !ended && v->ready <= 0) { memset(buf, 0, sizeof(float) * 2 * MIX_BLOCK); return 0; } /* waits for the disk */
    mix_resample_stereo(buf, part[BEFORE], v->at & 0xffffffffu, step, MIX_BLOCK, mix_table(step));
    v->at += step * MIX_BLOCK;
    atomic_store_explicit(&v->file->read, v->at >> 32, memory_order_release);
    return ended && have <= 0;
}

static float curve(float x) { return x * x * (3 - 2 * x); }

static void mix_voice(voice *v, float *out, float *send) {
    float buf[2 * (MIX_BLOCK + 8)] __attribute__((aligned(32)));
    const int ch = v->snd->channels, stopping = v->fade_step > 0;
    float left, right, wet, cutoff;
    aim_voice(v, &left, &right, &wet, &cutoff);
    if (v->fresh) {
        v->left = left;
        v->right = right;
        v->wet = wet;
        v->cutoff = cutoff;
        v->ready = !v->file;
        v->fresh = 0;
    }
    left = glide(v->left, left);
    right = glide(v->right, right);
    wet = glide(v->wet, wet);
    v->cutoff *= powf(cutoff / v->cutoff, 0.05f); /* in even steps to the ear, or the filter jumps */

    const float before = curve(v->fade) * curve(v->rise) * v->ready;
    if (stopping) v->fade = maxf(v->fade - v->fade_step, 0);
    v->rise = minf(v->rise + MIX_BLOCK / (RATE * LOOP_FADE), 1);
    const int silent = !v->file && v->left + v->right + left + right < 1e-6f;
    float ready = 1;
    const int over = v->file ? read_stream(v, buf, &ready) : read_memory(v, buf, silent);
    v->ready = ready;
    const float after = curve(v->fade) * curve(v->rise) * v->ready;
    if (!silent) {
        /* Always runs, so its memory never goes stale. Blends to a plain wire at the open end. */
        const float x = minf(v->cutoff, OPEN_CUTOFF), open = smoothf(OPEN_CUTOFF * 0.8f, OPEN_CUTOFF, x), coeff = lerpf(1 - expf(-2 * PI_F * x / RATE), 1, open);
        mix_lowpass(buf, MIX_BLOCK, ch, coeff, v->low);
        mix_lowpass(buf, MIX_BLOCK, ch, coeff, v->low2);
        const float l0 = v->left * before, r0 = v->right * before, l1 = left * after, r1 = right * after;
        const float gain[4] = { l0, r0, (l1 - l0) / MIX_BLOCK, (r1 - r0) / MIX_BLOCK };
        (ch == 1 ? mix_add_mono : mix_add_stereo)(out, buf, MIX_BLOCK, gain);
        if (v->wet + wet > 1e-4f) {
            const float echo[4] = { l0 * v->wet, r0 * v->wet, (l1 * wet - l0 * v->wet) / MIX_BLOCK, (r1 * wet - r0 * v->wet) / MIX_BLOCK };
            (ch == 1 ? mix_add_mono : mix_add_stereo)(send, buf, MIX_BLOCK, echo);
        }
    }
    v->left = left;
    v->right = right;
    v->wet = wet;
    if (over || (stopping && v->fade <= 0)) end_voice(v);
}

/* Slow, soft-kneed and shallow: loud scenes lean on it, quiet ones never touch it */
static void compress(float *block) {
    float sum = 0;
    for (int i = 0; i < 2 * MIX_BLOCK; i++) sum += block[i] * block[i];
    const float over = 10 * log10f(sum / (2 * MIX_BLOCK) + 1e-9f) + 17, knee = 8;
    const float excess = over <= -knee / 2 ? 0 : over >= knee / 2 ? over : (over + knee / 2) * (over + knee / 2) / (2 * knee);
    g_mix.excess += (excess - g_mix.excess) * (excess > g_mix.excess ? 0.3f : 0.025f);
    const float target = powf(10, -g_mix.excess * 0.5f / 20), slope = (target - g_mix.squeeze) / MIX_BLOCK;
    float gain = g_mix.squeeze;
    for (int i = 0; i < MIX_BLOCK; i++) { gain += slope; block[2 * i] *= gain; block[2 * i + 1] *= gain; }
    g_mix.squeeze = target;
}

/* Gain that bends a peak into 0.8..0.97 */
static float limit_gain(float peak) { return peak <= 0.8f ? 1 : (0.8f + 0.17f * tanhf((peak - 0.8f) / 0.17f)) / peak; }

/* Delays by one block so that the gain is already down when a peak arrives */
static void limit_block(float *in) {
    float now = 0, next = 0, gain = g_mix.limit;
    for (int i = 0; i < 2 * MIX_BLOCK; i++) { now = maxf(now, fabsf(g_mix.delay[i])); next = maxf(next, fabsf(in[i])); }
    const float target = minf(minf(limit_gain(now), limit_gain(next)), g_mix.limit + (1 - g_mix.limit) * 0.03f + 1e-5f);
    const float slope = (target - gain) / MIX_BLOCK;
    for (int i = 0; i < MIX_BLOCK; i++) {
        gain += slope;
        for (int c = 0; c < 2; c++) {
            const float x = g_mix.delay[2 * i + c];
            g_mix.delay[2 * i + c] = in[2 * i + c];
            in[2 * i + c] = clampf(x * gain, -1, 1);
        }
    }
    g_mix.limit = target;
}

static void render(float *out, int frames) {
    const u32 csr = _mm_getcsr();
    _mm_setcsr(csr | 0x8040);          /* flush denormals, fading filters are full of them */
    while (frames > 0) {
        if (g_mix.block_at == MIX_BLOCK) {
            run_commands();
            if (g_offline) streams_fill();
            memset(g_mix.block, 0, sizeof g_mix.block);
            memset(g_mix.send, 0, sizeof g_mix.send);
            for (int i = 0; i < VOICES + TAILS; i++) if (g_mix.v[i].snd) mix_voice(&g_mix.v[i], g_mix.block, g_mix.send);
            for (int i = 0; i < VOICES; i++) atomic_store_explicit(&g_live[i], g_mix.v[i].snd ? g_mix.v[i].handle : 0, memory_order_relaxed);
            atomic_store_explicit(&g_started, g_mix.started, memory_order_release);
            reverb_block(&g_reverb, g_mix.send, g_mix.block, atomic_load_explicit(&g_muffle, memory_order_relaxed), 0.25f);
            for (int i = 0; i < 2 * MIX_BLOCK; i++) g_mix.block[i] *= MAKEUP;
            compress(g_mix.block);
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

/* Only what is loud comes back from hills and walls far off. Of a tool or a blow a little does, of what hands do nothing. */
static float echo_of(const char *name) {
    static const char *const loud[] = { "shot_", "turret", "coilgun", "plasma", "laser", "tesla", "explosion", "drone_shoot", "drone_die", "tree_fall", "rock_break", "build_collapse",
                                        "wolf_howl", "deer_call", "bear_roar", "human_shout", "mutant_moan", "raid_horn", "alarm" };
    static const char *const some[] = { "chop", "mine", "hit_wood", "hit_stone", "hit_metal", "build_", "door_metal", "ricochet", "drone_alert" };
    for (size_t i = 0; i < COUNT(loud); i++) if (!strncmp(name, loud[i], strlen(loud[i]))) return 1;
    for (size_t i = 0; i < COUNT(some); i++) if (!strncmp(name, some[i], strlen(some[i]))) return 0.3f;
    return 0;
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
    g_sounds[i].echo = echo_of(name);
    memset(g_sounds[i].recent, 255, sizeof g_sounds[i].recent);
}

static int is_loop(const char *name) { return strstr(name, "_loop") != 0; }

/* "step_2" belongs to "step": returns the length of the base name, 0 without a number */
static size_t variant_base(const char *name) {
    size_t n = strlen(name);
    while (n && name[n - 1] >= '0' && name[n - 1] <= '9') n--;
    return n > 1 && name[n] && name[n - 1] == '_' ? n - 1 : 0;
}

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

/* Music is played from disk, everything else is kept in memory */
static int is_music(const char *name) { return !strncmp(name, "music_", 6); }

typedef struct loading { char (*names)[48]; sound_data *data; int count; _Atomic int next; } loading;
static void *load_worker(void *arg) {
    loading *w = arg;
    for (int i; (i = atomic_fetch_add(&w->next, 1)) < w->count;) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s", g_dir, w->names[i]);
        const int ogg = !strcmp(w->names[i] + strlen(w->names[i]) - 4, ".ogg"), loop = is_loop(w->names[i]);
        if (!ogg) sound_load_wav(&w->data[i], path, loop);
        else if (!is_music(w->names[i])) sound_load_ogg(&w->data[i], path, loop);
        else stream_probe(&w->data[i], path);
    }
    return 0;
}

/* <name>.wav or .ogg. A broken file only costs a log line. */
static void load_files(void) {
    DIR *d = g_dir[0] ? opendir(g_dir) : 0;
    if (!d) return;
    loading w = { .names = calloc(MAX_DATA, sizeof *w.names) };
    for (struct dirent *e; w.names && w.count < MAX_DATA && (e = readdir(d));) {
        const size_t n = strlen(e->d_name);
        if (n < 5 || n - 4 >= sizeof g_sounds[0].name || (strcmp(e->d_name + n - 4, ".wav") && strcmp(e->d_name + n - 4, ".ogg"))) continue;
        memcpy(w.names[w.count++], e->d_name, n + 1);
    }
    closedir(d);
    if (w.names) qsort(w.names, (size_t)w.count, sizeof *w.names, by_name); /* variants end up side by side */
    w.data = calloc((size_t)w.count + 1, sizeof *w.data);
    pthread_t threads[15];
    int n = 0;
    const int want = clampi((int)sysconf(_SC_NPROCESSORS_ONLN) - 1, 0, (int)COUNT(threads));
    if (w.data) {
        while (n < want && !pthread_create(&threads[n], 0, load_worker, &w)) n++;
        load_worker(&w);
        while (n) pthread_join(threads[--n], 0);
    } else w.count = 0;
    char last[40] = "";
    for (int i = 0; i < w.count; i++) {
        char *name = w.names[i];
        if (!w.data[i].frames) { log_msg("audio: can't use %s/%s", g_dir, name); continue; }
        const int first = g_data_count++;
        g_data[first] = w.data[i];
        if (!w.data[i].data) strcpy(g_paths[first], name);
        name[strlen(name) - 4] = 0;
        add_sound(name, first, 1);
        const size_t base = variant_base(name);
        char group[40] = "";
        memcpy(group, name, base);
        const int g = base ? find_sound(group) : -1;
        if (g >= 0 && !strcmp(last, group) && g_sounds[g].first + g_sounds[g].count == first) g_sounds[g].count++;
        else if (base) add_sound(group, first, 1);
        strcpy(last, group);
    }
    free(w.data);
    free(w.names);
}

/* The exact name first, then with or without "_loop" */
static int resolve(const char *name) {
    int i = find_sound(name);
    char other[48];
    const size_t n = strlen(name);
    if (i >= 0 || n >= sizeof g_sounds[0].name) return i;
    if (n > 5 && !strcmp(name + n - 5, "_loop")) snprintf(other, sizeof other, "%.*s", (int)n - 5, name);
    else snprintf(other, sizeof other, "%s_loop", name);
    return find_sound(other);
}

static void free_sounds(void) {
    for (int i = 0; i < MAX_DATA; i++) free(g_data[i].mem);
    memset(g_data, 0, sizeof g_data);
    memset(g_paths, 0, sizeof g_paths);
    g_data_count = g_sound_count = 0;
}

/* Files first, synthesis fills the gaps */
static int make_sounds(const char *dir) {
    snprintf(g_dir, sizeof g_dir, "%s", dir ? dir : "");
    load_files();
    const int n = synth_count();
    u8 skip[MAX_SOUNDS] = { 0 };
    int total = 0;
    for (int i = 0; i < n; i++) { skip[i] = resolve(synth_get(i).name) >= 0; total += synth_get(i).variants; }
    if (g_data_count + total > MAX_DATA) { log_msg("audio: too many sounds"); return -1; }
    if (synth_all(g_data + g_data_count, skip)) return -1;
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
    return 0;
}

static void reset(int offline) {
    memset(&g_mix, 0, sizeof g_mix);
    g_mix.block_at = MIX_BLOCK;
    memset(&g_reverb, 0, sizeof g_reverb);
    mix_tables_init();
    g_mix.limit = g_mix.squeeze = 1;
    for (int i = 0; i < VOICES; i++) atomic_store(&g_live[i], 0);
    atomic_store(&g_started, g_mix.started = g_next_handle - 1);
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
    if (make_sounds(sound_dir) || streams_start()) { close_stream(); free_sounds(); return -1; }
    g_on = 1;
    return 0;
}

void audio_shutdown(void) {
    if (g_stream) close_stream();
    streams_stop();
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

int audio_sound(const char *name) { return g_on ? resolve(name) : -1; }

static u32 play(int id, audio_bus bus, int spatial, int loop, int dry, vec3 pos, float volume, float pitch, float range) {
    if (!g_on || id < 0 || id >= g_sound_count || (u32)bus >= BUS_COUNT || !(volume >= 0) || !(pitch > 0)) return 0;
    sound *s = &g_sounds[id];
    /* None of the last half of them again */
    const int barred = mini(s->count / 2, (int)COUNT(s->recent));
    int k = (int)rng_below(&g_rng, (u32)s->count);
    for (int i = 0; i < barred; i++) if (s->recent[i] == k) { k = (k + 1) % s->count; i = -1; }
    memmove(s->recent + 1, s->recent, sizeof s->recent - 1);
    s->recent[0] = (u8)mini(k, 255);
    const sound_data *snd = &g_data[s->first + k];
    loop = loop || snd->loop;
    if (bus == BUS_SFX && !loop) { /* no two steps alike */
        pitch *= exp2f(rng_range(&g_rng, -0.045f, 0.045f));
        volume *= rng_range(&g_rng, 0.94f, 1.06f);
    }
    stream *file = 0;
    if (!snd->data) {
        char path[560];
        snprintf(path, sizeof path, "%s/%s", g_dir, g_paths[s->first + k]);
        if (!(file = stream_open(path, loop))) return 0;
    }
    const command c = { .op = OP_PLAY, .bus = (u8)bus, .spatial = (u8)spatial, .loop = (u8)loop, .echo = dry ? 0 : s->echo, .handle = g_next_handle, .snd = snd, .file = file,
                        .pos = pos, .volume = volume, .pitch = pitch, .range = maxf(range, 1), .time = g_offline ? 0 : now_ns() };
    if (!post(&c)) { if (file) atomic_store(&file->state, STREAM_DROPPED); return 0; }
    if (++g_next_handle == 0) g_next_handle = 1;
    return c.handle;
}

u32 audio_play(int id, audio_bus bus, float volume, float pitch) { return play(id, bus, 0, 0, 0, v3(0, 0, 0), volume, pitch, 1); }
u32 audio_play_at(int id, audio_bus bus, vec3 pos, float volume, float pitch, float range) { return play(id, bus, 1, 0, 0, pos, volume, pitch, range); }
u32 audio_play_dry(int id, vec3 pos, float volume, float pitch, float range) { return play(id, BUS_SFX, 1, 0, 1, pos, volume, pitch, range); }
u32 audio_loop(int id, audio_bus bus, float volume, float pitch) { return play(id, bus, 0, 1, 0, v3(0, 0, 0), volume, pitch, 1); }

int audio_playing(u32 handle) {
    if (!g_on || !handle) return 0;
    if ((i32)(handle - atomic_load_explicit(&g_started, memory_order_acquire)) > 0) return 1; /* still in the ring */
    for (int i = 0; i < VOICES; i++) if (atomic_load_explicit(&g_live[i], memory_order_relaxed) == handle) return 1;
    return 0;
}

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
