#include "audio/stream.h"
#include "audio/synth.h"
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <vorbis/vorbisfile.h>

static stream g_streams[STREAMS];
static pthread_t g_thread;
static _Atomic int g_running;

static void close_file(stream *s) {
    if (s->file) { ov_clear(s->file); free(s->file); }
    s->file = 0;
}

/* Tops up one stream, in steps small enough to be fair to the others. Returns whether it did something. */
static int fill(stream *s) {
    const int state = atomic_load_explicit(&s->state, memory_order_acquire);
    if (state == STREAM_DROPPED) { close_file(s); atomic_store_explicit(&s->state, STREAM_FREE, memory_order_release); return 0; }
    if (state != STREAM_OPEN) return 0;
    if (!s->file) {
        OggVorbis_File *file = calloc(1, sizeof *file);
        if (!file || ov_fopen(s->path, file)) { free(file); int open = STREAM_OPEN; atomic_compare_exchange_strong(&s->state, &open, STREAM_ENDED); return 0; }
        s->file = file;
    }
    u64 written = atomic_load_explicit(&s->written, memory_order_relaxed);
    const u64 used = written - atomic_load_explicit(&s->read, memory_order_acquire);
    /* What was just played stays readable for the resampler */
    if (used + 8192 > STREAM_FRAMES) return 0;
    int section;
    const u32 at = (u32)(written % STREAM_FRAMES), room = (STREAM_FRAMES - at) * 4;
    const long got = ov_read(s->file, (char *)s->ring[at], room < 16384 ? (int)room : 16384, 0, 2, 1, &section);
    if (got > 0) { atomic_store_explicit(&s->written, written + (u64)got / 4, memory_order_release); return 1; }
    if (got == OV_HOLE) return 1;
    if (!got && s->loop && written && !ov_pcm_seek(s->file, 0)) return 1;
    int open = STREAM_OPEN;
    atomic_compare_exchange_strong(&s->state, &open, STREAM_ENDED);
    return 0;
}

void streams_fill(void) { for (int i = 0; i < STREAMS; i++) while (fill(&g_streams[i])) {} }

static void *reader(void *arg) {
    (void)arg;
    while (atomic_load(&g_running)) {
        int busy = 0;
        for (int i = 0; i < STREAMS; i++) busy |= fill(&g_streams[i]);
        if (!busy) nanosleep(&(struct timespec){ 0, 30000000 }, 0);
    }
    return 0;
}

int streams_start(void) {
    atomic_store(&g_running, 1);
    if (!pthread_create(&g_thread, 0, reader, 0)) return 0;
    atomic_store(&g_running, 0);
    return -1;
}

void streams_stop(void) {
    if (atomic_exchange(&g_running, 0)) pthread_join(g_thread, 0);
    for (int i = 0; i < STREAMS; i++) { close_file(&g_streams[i]); atomic_store(&g_streams[i].state, STREAM_FREE); }
}

stream *stream_open(const char *path, int loop) {
    for (int i = 0; i < STREAMS; i++) {
        stream *s = &g_streams[i];
        if (atomic_load_explicit(&s->state, memory_order_acquire) != STREAM_FREE || strlen(path) >= sizeof s->path) continue;
        strcpy(s->path, path);
        s->loop = loop;
        atomic_store(&s->written, 0);
        atomic_store(&s->read, 0);
        atomic_store_explicit(&s->state, STREAM_OPEN, memory_order_release);
        return s;
    }
    return 0;
}

int stream_copy(const stream *s, i16 *dst, i64 at, int frames) {
    const i64 written = (i64)atomic_load_explicit(&s->written, memory_order_acquire);
    for (int i = 0; i < frames; i++) {
        const i64 k = at + i;
        const int there = k >= 0 && k < written;
        dst[2 * i] = there ? s->ring[k % STREAM_FRAMES][0] : 0;
        dst[2 * i + 1] = there ? s->ring[k % STREAM_FRAMES][1] : 0;
    }
    return (int)(written - at < 0 ? 0 : written - at > 1 << 20 ? 1 << 20 : written - at);
}

int stream_probe(sound_data *out, const char *path) {
    OggVorbis_File file;
    *out = (sound_data){ 0 };
    if (ov_fopen(path, &file)) return -1;
    const vorbis_info *info = ov_info(&file, -1);
    const i64 frames = ov_pcm_total(&file, -1);
    const int ok = info && info->channels == 2 && info->rate >= 8000 && info->rate <= 96000 && frames > 0 && ov_streams(&file) == 1;
    if (ok) *out = (sound_data){ .frames = (u32)(frames < 1 << 30 ? frames : 1 << 30), .rate = (u32)info->rate, .channels = 2, .gain = 1 };
    ov_clear(&file);
    return ok ? 0 : -1;
}

int sound_load_ogg(sound_data *out, const char *path, int loop) {
    OggVorbis_File file;
    *out = (sound_data){ 0 };
    if (ov_fopen(path, &file)) return -1;
    int result = -1;
    const vorbis_info *info = ov_info(&file, -1);
    const i64 frames = ov_pcm_total(&file, -1);
    if (info && ov_streams(&file) == 1 && info->channels >= 1 && info->channels <= 2 && info->rate >= 1000 && info->rate <= 384000 && frames > 0 && frames < 1 << 25) {
        const int channels = info->channels;
        const char *tag = vorbis_comment_query(ov_comment(&file, -1), "PAD", 0);
        const i64 pad = tag ? strtol(tag, 0, 10) : 0;
        float *mem = malloc((size_t)frames * (size_t)channels * sizeof *mem);
        i64 have = 0;
        for (int section; mem && have < frames;) {
            float **pcm;
            const long got = ov_read_float(&file, &pcm, 4096, &section);
            if (got <= 0) break;
            for (long i = 0; i < got && have < frames; i++, have++) for (int c = 0; c < channels; c++) mem[have * channels + c] = pcm[c][i];
        }
        if (mem && have == frames && pad >= 0 && pad < frames / 2) result = sound_pack(out, mem + pad * channels, (u32)(frames - 2 * pad), channels, (u32)info->rate, loop, 1);
        free(mem);
    }
    ov_clear(&file);
    return result;
}
