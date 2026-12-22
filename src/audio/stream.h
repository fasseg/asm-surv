/* Ogg Vorbis: short files are decoded at once, music is read from disk while it plays. */
#pragma once
#include "audio/mix.h"
#include <stdatomic.h>

enum { STREAMS = 4, STREAM_FRAMES = 1 << 17 };
typedef enum stream_state { STREAM_FREE, STREAM_OPEN, STREAM_ENDED, STREAM_DROPPED } stream_state;

typedef struct stream {
    _Atomic int state;                 /* the main thread opens, the reader ends, whoever plays it drops */
    _Atomic u64 written, read;         /* frames, by the reader and the audio thread */
    int loop;
    char path[512];
    void *file;                        /* the reader's own */
    i16 ring[STREAM_FRAMES][2];
} stream;

int streams_start(void);               /* starts the reader thread. 0 or -1 */
void streams_stop(void);
void streams_fill(void);               /* what the reader does, for rendering without it */
stream *stream_open(const char *path, int loop); /* 0 when all are busy */
/* Copies frames from position at, silence before the start and where nothing is ready. Returns the frames that were there after at. */
int stream_copy(const stream *s, i16 *dst, i64 at, int frames);

int sound_load_ogg(sound_data *out, const char *path, int loop); /* the comment PAD=n names frames to cut at both ends */
int stream_probe(sound_data *out, const char *path);             /* rate and length only. Stereo or -1 */
