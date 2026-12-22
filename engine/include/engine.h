/* Public C API. Keep in sync with engine.inc (checked by make test). */
#ifndef ENGINE_H
#define ENGINE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { ENG_VALIDATION = 1, ENG_VSYNC = 2 };

typedef struct eng_frame {
    uint64_t index;
    double time;
    float dt;
    uint32_t width, height;
    uint32_t reserved;
} eng_frame;

typedef struct eng_desc {
    const char *title;
    uint32_t width, height;
    uint32_t flags;
    uint32_t reserved;
    uint64_t max_frames; /* 0 = run until closed */
    void (*init)(void *user);
    void (*update)(void *user, const eng_frame *frame);
    void (*shutdown)(void *user);
    void *user;
} eng_desc;

typedef struct eng_input {
    uint64_t keys_down[4];    /* bitset by evdev keycode */
    uint64_t keys_pressed[4]; /* went down this frame */
    float mouse_x, mouse_y;
    float mouse_dx, mouse_dy; /* raw, unaccelerated */
    float wheel;
    uint32_t buttons;         /* bit 0 left, 1 right, 2 middle */
    uint32_t focused;
    uint32_t reserved;
} eng_input;

typedef struct eng_arena {
    uint8_t *base;
    uint64_t cap, used;
} eng_arena;

/* Call once per process. 0 = ok, 3 = validation errors. Fatal setup errors exit(1). */
int eng_run(const eng_desc *desc);
void eng_quit(void);
const eng_input *eng_input_get(void);
void eng_mouse_capture(int on);
void eng_fullscreen(int on);

uint64_t eng_time_ns(void);
void eng_log(const char *line);
_Noreturn void eng_panic(const char *msg);
int eng_streq(const char *a, const char *b);
uint64_t eng_parse_u64(const char *s);

int eng_arena_init(eng_arena *a, uint64_t cap); /* 0 or -errno */
void *eng_arena_alloc(eng_arena *a, uint64_t size, uint64_t align); /* align: power of two <= 4096 */
void eng_arena_reset(eng_arena *a);
void eng_arena_free(eng_arena *a);

#ifdef __cplusplus
}
#endif
#endif
