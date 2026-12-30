/* Public C API. Keep in sync with engine.inc (checked by make test). */
#ifndef ENGINE_H
#define ENGINE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { ENG_VALIDATION = 1, ENG_VSYNC = 2, ENG_FULLSCREEN = 4,
       ENG_HEADLESS = 8 /* no window or input, renders at the requested size */,
       ENG_FX = 16 /* the full renderer: terrain, sky, water, post effects, UI. See the end of this file */ };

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
    uint32_t buttons_pressed; /* went down this frame */
    uint64_t keys_released[4];
    uint64_t keys_typed[4];   /* pressed or auto-repeated this frame */
    char text[32];            /* typed this frame, UTF-8, follows the keyboard layout */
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
    uint32_t *tint;           /* ENG_FX: bits 0-23 colour (green below 0x59 puts emissive parts out), 24-30 glow that looks the same at any exposure, but 16 to 1 there: emissive parts going out, 1 is out, 31 exposed to weather. Default 0x80ffffff */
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

/* --- ENG_FX --- */

#define ENG_NO_MESH 0xffffffffu      /* instance mesh id that draws nothing */

/* Tell the engine which instances changed. moved: transforms. Otherwise also mesh ids and tints. */
void eng_scene_touch(uint64_t first, uint64_t count, int moved_only);
/* The application's own data inside the pak, mapped until exit. 0 if there is none. */
const void *eng_pak_extra(uint64_t *size);

/* Texture detail. skip: 0 to 2, how many of the largest mips of every texture are left out. No texture gets
 * smaller than 512 that way. whole, if given, is asked once per load which textures stay as they are, fonts
 * and data for instance: it gets the pak's extra section and one zeroed byte per texture to set.
 * Before eng_scene_load it only sets what the load does. After it the textures are loaded again, which
 * waits for the GPU and takes about as long as the load took: from the update callback, not every frame.
 * If the device's memory budget cannot hold the textures, the load skips more and says so. */
typedef void eng_texture_whole_fn(const void *extra, uint64_t extra_size, uint8_t *whole, uint32_t count);
void eng_texture_detail(uint32_t skip, eng_texture_whole_fn *whole);

typedef struct eng_gpu_memory {      /* bytes of device memory the engine holds */
    uint64_t textures, meshes;       /* meshes: vertices, indices, materials, skinning */
    uint64_t targets, shadows;       /* targets: everything drawn into but the shadow map */
    uint64_t buffers;                /* instances, draws, lights, per-frame data */
    uint64_t budget, usage;          /* what the driver grants this program and counts as used, 0 without VK_EXT_memory_budget.
                                        With eng_gpu_memory_limit: that limit and what the engine holds */
} eng_gpu_memory;
void eng_gpu_memory_get(eng_gpu_memory *out);  /* asks the driver: for a command or a debug line, not every frame */
/* Allocations beyond this many bytes end the program as a full device would: with the list of what is held
 * and the advice to lower the detail. 0, the default: only the device's own limit. */
void eng_gpu_memory_limit(uint64_t bytes);

typedef struct eng_env {             /* the world's look, read every frame. Colours are linear */
    float sun_color[3], ambient;     /* light of whatever eng_sun_set points at: sun or moon. ambient scales the sky's light, 1 as its picture is */
    float fog_color[3], fog_density; /* density per metre at fog_base */
    float fog_falloff, fog_base, cloud_cover, cloud_dark;
    float wind[2], wind_strength, water_level;
    float wave_height, water_murk, rain, snow;
    float wetness, snow_cover, dust, stars;
    float exposure, saturation, vignette, grain;
    float tint[3], tint_strength;
    float sky_sun[3], flash;         /* unit vector to the real sun, also below the horizon; lightning */
} eng_env;

typedef struct eng_gfx {             /* quality settings, may change at any time */
    float render_scale;              /* 0.4..1 */
    uint32_t taa, shadow_size;       /* shadow_size: 1024..4096 */
    float shadow_distance;
    uint32_t ao, ssr, fog, bloom;    /* ao 0..3, ssr 0..2, fog 0 flat 1 volumetric */
    uint32_t clouds, water;          /* 0..2 */
    float grass_density, grass_distance; /* blades per square metre, metres */
    float lod_scale, sharpen, motion_blur; /* lod_scale 1 = one pixel of error, less is coarser */
    uint32_t vsync, anisotropy;      /* anisotropy 0..3: 1x 4x 8x 16x */
    float mip_bias, brightness;
    uint32_t debug_view;             /* 0 none 1 ao 2 normals 3 motion 4 roughness 5 sky 6 depth 7 surroundings 8 indoor light */
    /* Indoor light: within 24 m of the camera (10 m above, 6 m below) rooms get the sky's light only through their
     * openings, and that of lamps and sun patches off their walls. Whatever is drawn counts as a wall, but for skinned
     * meshes, plants and what is smaller than 0.75 m. 0 none, 1 followed at half the pace and without sun patches, 2 all */
    uint32_t indoor, spare;
} eng_gfx;

typedef struct eng_ground { uint32_t base, normal, mr; float tile; } eng_ground;
typedef struct eng_sprite { float pos[3], size; float vel[3], rot; uint32_t color; float glow; uint32_t kind; float stretch; } eng_sprite; /* kind 0 smoke 1 spark 2 chip 3 ring 4 flame 5 drop: round and soft */
typedef struct eng_line { float a[3]; uint32_t color; float b[3]; float width; } eng_line;
typedef struct eng_quad {
    float x0, y0, x1, y1;            /* pixels */
    float u0, v0, u1, v1;
    uint32_t color, color2;          /* sRGB 0xAABBGGRR, top to bottom gradient */
    uint32_t texture, kind;          /* kind: ENG_QUAD_* | (1 + index of the clipping quad) << 8 */
    float radius, border, p0, p1;
} eng_quad;
enum { ENG_QUAD_BOX, ENG_QUAD_IMAGE, ENG_QUAD_GLYPH, ENG_QUAD_ARC, ENG_QUAD_LINE,
       ENG_QUAD_TERRAIN };           /* the ground from above: u, v are world x, z in metres, p0 the water level */
enum { ENG_MAX_SPRITES = 8192, ENG_MAX_LINES = 8192, ENG_MAX_QUADS = 16384, ENG_MAX_BONES = 16384, ENG_MAX_SKIN_JOBS = 4096 };
typedef struct eng_skin_vertex { uint8_t bones[4], weights[4]; } eng_skin_vertex;
typedef struct eng_pass_time { char name[8]; float ms; } eng_pass_time;

eng_env *eng_env_get(void);          /* writable, used by the next frame */
/* Keeps rain and snow out of buildings: 32 x 32 cells of 0.75 m, wrapping: cell (floor(x / 0.75) & 31) + 32 * (floor(z / 0.75) & 31).
 * Nothing falls below the height stored there. Writable, read every frame. */
float *eng_roof_get(void);
/* Keeps grass off built ground further out: 256 x 256 bits, cells of 0.75 m, wrapping: bit x & 31 of word (x & 255) / 32 + 8 * (z & 255)
 * with x = floor(world x / 0.75), z likewise. Writable, read every frame. */
uint32_t *eng_cover_get(void);
void eng_gfx_set(const eng_gfx *g);
void eng_gfx_reset_history(void);    /* after a camera cut */
/* n x n samples, rows along z, centred on the origin. splat: eight 4-bit layer weights. Copied.
 * Layer 4 is the rock of steep ground. Two layers the splat does not name: 8 the bedded rock of dry country
 * (where layers 0 and 1 are painted into the rock), 9 the scree below walls. base UINT32_MAX for none.
 * May be called again with the same n, which waits for the GPU. n 0: no ground until the next call, the rest is ignored. */
void eng_terrain_set(const float *heights, const uint32_t *splat, uint32_t n, float step, const eng_ground ground[10]);
/* Hollows: air under the ground, caves and cellars. Boxes turned about the upright axis: a point p is inside where
 * |cos * dx - sin * dz| < half[0], |dy| < half[1], |sin * dx + cos * dz| < half[2] with d = p - center.
 * Where the ground's surface runs through one it is not drawn and nothing grows, up to 200 m from the camera (gone by
 * 240 m: far away the ground is whole, so fill the opening with something that is drawn that far). It still casts
 * its shadow. Indoor light: the air of a hollow is open, the ground around it is rock that gives little light back
 * and lets none through, so a hollow is lit by what gets in at its openings and by lamps. Beyond the indoor light's
 * reach, and with eng_gfx.indoor 0, what lies in a hollow has no light from the sky at all. The sun reaches into a
 * hollow through the open air alone, where the ground's surface runs through it: no walls are needed against it.
 * All of this holds for what is inside the boxes: let them take in every side that is seen from inside.
 * Copied, 64 at most, the nearest ones are enough. 0 for none, the default. */
typedef struct eng_hollow { float center[3], sin_yaw; float half[3], cos_yaw; } eng_hollow;
enum { ENG_MAX_HOLLOWS = 64 };
void eng_hollows_set(const eng_hollow *boxes, uint32_t count);
/* Tufts between the blades of grass, 8 columns of variants in rows: dry, green, undergrowth, wet ground.
 * Alpha masked, roots at the bottom. UINT32_MAX for none, the default. */
void eng_grass_set(uint32_t texture, uint32_t normal_texture);
/* Tiling linear noise in rgb that breaks up the dirt and wear of painted materials. UINT32_MAX for none, the default: no dirt or wear. */
void eng_noise_set(uint32_t texture);
/* These keep the pointer: the arrays must stay valid until the next frame has been drawn. */
void eng_sprites_set(const eng_sprite *s, uint32_t count);  /* sort back to front */
void eng_lines_set(const eng_line *l, uint32_t count);
void eng_quads_set(const eng_quad *q, uint32_t count);
/* Skinning. Upload all skin vertices once, make a private copy of a mesh for each character part,
 * then pose it whenever it moves. bones: row-major 3x4 matrices, mesh space to mesh space. */
void eng_skin_vertices_set(const eng_skin_vertex *v, uint32_t count);
/* A copy of one of the pak's meshes: a new mesh id, or ENG_NO_MESH when there is no room, see eng_skin_usage.
 * It draws nothing until it is posed. Rarely waits for the GPU: when every id is taken but some are of copies
 * destroyed in the last two frames. */
uint32_t eng_skin_create(uint32_t mesh, uint32_t skin_first, uint32_t vertex_count);
/* Gives the copy's vertices, draw slots and id back. Its instances must be gone or changed before the next frame is
 * drawn (eng_scene_touch): one that still shows the mesh ends the program, like any instance of a mesh that
 * does not exist. So does posing or destroying it again. ENG_NO_MESH is ignored. */
void eng_skin_destroy(uint32_t mesh);
/* bones 0: the bones of the call before, for clothes on the same skeleton as the body. Without a call the mesh keeps
 * its last pose, which is how far or unseen figures are animated less often. Of two calls in a frame the later counts. */
void eng_skin_pose(const uint32_t *meshes, uint32_t mesh_count, const float *bones, uint32_t bone_count);
/* Whether the copy has a pose. 0 from eng_skin_create until eng_skin_pose took it, which it does not when a frame
 * has too many, and for anything that is not a copy. Until then the copy draws nothing. */
int eng_skin_posed(uint32_t mesh);
typedef struct eng_skin_usage {      /* the room of the copies is fixed, this is how much of it they hold */
    uint32_t copies, copy_limit;
    uint32_t cutouts, cutout_limit;  /* of the copies, those with cut-out materials */
    uint32_t vertices, vertex_limit;
    uint32_t largest_free, free_ranges; /* the longest run of free vertices, a copy with more cannot be made, and how many runs there are */
    uint32_t resting, waits;         /* ids of destroyed copies that frames in flight may still use; how often eng_skin_create has waited for them */
    uint32_t unposed, bones;         /* copies that were never posed: they draw nothing; bones that came with poses since the last frame, 0: none to share */
} eng_skin_usage;
void eng_skin_usage_get(eng_skin_usage *out);
/* Whether one of these instances was in view with nothing in front of it when the GPU last looked, a frame or two ago.
 * Shadows do not count. 1 before the first frame. */
int eng_seen(uint64_t first, uint64_t count);
uint32_t eng_pass_times(eng_pass_time *out, uint32_t max);  /* smoothed, "CPU" first */

#ifdef __cplusplus
}
#endif
#endif
