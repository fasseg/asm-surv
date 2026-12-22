#include "audio/synth.h"
#include <stdio.h>
#include <stdlib.h>

int sound_pack(sound_data *out, const float *samples, u32 frames, int channels, u32 rate, int loop, float level) {
    *out = (sound_data){ 0 };
    if (frames < 1 || frames > 1u << 28 || channels < 1 || channels > 2) return -1;
    const size_t ch = (size_t)channels, n = frames * ch;
    i16 *mem = calloc((GUARD_BEFORE + (size_t)frames + GUARD_AFTER) * ch, sizeof *mem);
    if (!mem) return -1;
    float peak = 1e-6f;
    for (size_t i = 0; i < n; i++) peak = maxf(peak, fabsf(samples[i]));
    i16 *data = mem + GUARD_BEFORE * ch;
    for (size_t i = 0; i < n; i++) data[i] = (i16)lrintf(clampf(samples[i] / peak, -1, 1) * 32767);
    if (loop) {
        for (size_t i = 0; i < GUARD_AFTER * ch; i++) data[n + i] = data[i % n];
        for (size_t i = 1; i <= GUARD_BEFORE * ch; i++) data[-(ptrdiff_t)i] = data[n - 1 - (i - 1) % n];
    }
    *out = (sound_data){ mem, data, frames, rate, (u8)channels, (u8)(loop != 0), peak * level };
    return 0;
}

static u32 le32(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 le16(const u8 *p) { return p[0] | (u32)p[1] << 8; }

static int parse_wav(sound_data *out, const u8 *file, size_t size, int loop) {
    if (size < 12 || memcmp(file, "RIFF", 4) || memcmp(file + 8, "WAVE", 4)) return -1;
    u32 format = 0, channels = 0, rate = 0, bits = 0;
    for (size_t at = 12; at + 8 <= size;) {
        const u8 *body = file + at + 8;
        const size_t room = size - at - 8, length = le32(file + at + 4);
        if (!memcmp(file + at, "fmt ", 4) && length >= 16 && length <= room) {
            format = le16(body); channels = le16(body + 2); rate = le32(body + 4); bits = le16(body + 14);
            if (format == 0xfffe && length >= 26) format = le16(body + 24);
        } else if (!memcmp(file + at, "data", 4)) {
            const int pcm = format == 1 && bits == 16, real = format == 3 && bits == 32;
            if ((!pcm && !real) || channels < 1 || channels > 2 || rate < 1000 || rate > 384000) return -1;
            const size_t samples = (length < room ? length : room) / (bits / 8) / channels * channels;
            if (!samples) return -1;
            float *f = malloc(samples * sizeof *f);
            if (!f) return -1;
            for (size_t i = 0; i < samples; i++) {
                if (pcm) f[i] = (float)(i16)le16(body + 2 * i) * 0x1p-15f;
                else {
                    const u32 word = le32(body + 4 * i);
                    memcpy(&f[i], &word, 4);
                    if (!(fabsf(f[i]) < 16)) f[i] = 0;
                }
            }
            const int result = samples / channels > 1u << 28 ? -1 : sound_pack(out, f, (u32)(samples / channels), (int)channels, rate, loop, 1);
            free(f);
            return result;
        }
        if (length + (length & 1) > room) break;
        at += 8 + length + (length & 1);
    }
    return -1;
}

int sound_load_wav(sound_data *out, const char *path, int loop) {
    *out = (sound_data){ 0 };
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int result = -1;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);
    u8 *file = size > 0 && size < 1l << 30 ? malloc((size_t)size) : 0;
    if (file && fread(file, 1, (size_t)size, f) == (size_t)size) result = parse_wav(out, file, (size_t)size, loop);
    free(file);
    fclose(f);
    return result;
}
