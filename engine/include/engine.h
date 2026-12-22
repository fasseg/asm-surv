/* Public C API. Keep in sync with engine.inc (checked by make test). */
#ifndef ENGINE_H
#define ENGINE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { ENG_VALIDATION = 1, ENG_VSYNC = 2, ENG_FULLSCREEN = 4,
       ENG_HEADLESS = 8 /* no window or input, renders at the requested size */ };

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

typedef struct eng_transforms { /* SoA, one float per object in each array */
    const float *px, *py, *pz;
    const float *qx, *qy, *qz, *qw; /* unit quaternions */
    const float *scale;
} eng_transforms;

typedef struct eng_spheres { /* SoA */
    const float *x, *y, *z, *r;
} eng_spheres;

typedef struct eng_camera {
    float pos[3];
    float yaw;   /* radians, 0 looks down -z */
    float pitch; /* positive looks up */
    float fov_y;
    float near;
} eng_camera;

/* Instance arrays are writable. Call eng_scene_changed after touching them or count. */
typedef struct eng_scene {
    float *px, *py, *pz;
    float *qx, *qy, *qz, *qw; /* unit quaternions */
    float *scale;             /* uniform, positive */
    uint32_t *mesh;
    uint64_t count, capacity;
    uint32_t mesh_count;
    float bounds_min[3], bounds_max[3];
    uint32_t reserved;
} eng_scene;

typedef struct eng_light {
    float pos[3];
    float radius;   /* no effect beyond */
    float color[3]; /* linear, intensity included */
    float pad;
} eng_light;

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

/* Scene. Load once, from the init callback. extra = room for instances beyond the file's.
 * Returns 0, or -1 if the file is missing or not a valid pak. */
int eng_scene_load(const char *path, uint64_t extra);
eng_scene *eng_scene_get(void);
void eng_scene_changed(void);
void eng_scene_moved(void); /* cheaper, when only transforms changed */
void eng_camera_set(const eng_camera *c);
void eng_lights_set(const eng_light *lights, uint32_t count); /* copied, 256 at most */
void eng_overlay(int on); /* frame timings on screen */
void eng_sun_set(const float to_sun[3]); /* unit vector */

/* Saves the next rendered frame as a PPM. Stalls, for tests and bug reports. */
void eng_screenshot(const char *path);
enum { ENG_DEBUG_NO_OCCLUSION = 1, ENG_DEBUG_NO_CULLING = 2, ENG_DEBUG_NO_LOD = 4, ENG_DEBUG_NO_SHADOWS = 8 };
void eng_debug_set(uint32_t flags);

/* Jobs. eng_run starts and stops them itself. Workers: performance + efficiency cores. */
typedef void (*eng_job_fn)(void *ctx, uint64_t begin, uint64_t end, uint32_t worker);
uint32_t eng_jobs_init(uint32_t max_workers); /* 0 = automatic, returns the count */
void eng_jobs_shutdown(void);
/* Main thread only. worker 0 is the caller. Nested calls run inline. */
void eng_parallel_for(eng_job_fn fn, void *ctx, uint64_t count, uint64_t grain);

/* Matrices are column-major. World is right-handed, y up. Clip is Vulkan, reverse-Z. */
/* Object i becomes a row-major 3x4 matrix at out + 12 * i. */
void eng_transforms_build(const eng_transforms *t, float *out, uint64_t begin, uint64_t end);
/* Same with non-temporal stores, for mapped GPU memory. out + 12 * begin must be 32-byte aligned. */
void eng_transforms_stream(const eng_transforms *t, float *out, uint64_t begin, uint64_t end);
/* Writes visible indices, returns how many. out needs room for (end - begin) rounded up to 8. */
uint64_t eng_cull_spheres(const eng_spheres *s, const float planes[24], uint64_t begin, uint64_t end, uint32_t *out);
void eng_sincos(const float *angles, float *sin, float *cos, uint64_t n); /* |angle| < 8192 */
void eng_mat4_mul(float out[16], const float a[16], const float b[16]);
void eng_camera_matrix(const eng_camera *c, float aspect, float out[16]); /* world to clip */
void eng_frustum_planes(const float world_to_clip[16], float planes[24]);

int eng_arena_init(eng_arena *a, uint64_t cap); /* 0 or -errno */
void *eng_arena_alloc(eng_arena *a, uint64_t size, uint64_t align); /* align: power of two <= 4096 */
void eng_arena_reset(eng_arena *a);
void eng_arena_free(eng_arena *a);

#ifdef __cplusplus
}
#endif
#endif
