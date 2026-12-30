#include "check.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

extern uint64_t align_probe_0(void), align_probe_1(void), align_probe_2(void), align_probe_5(void);
extern const uint32_t asm_layout[], asm_layout_count;
extern int cpu_init(void);

extern void test_math(void), test_jobs(void);
int checks, failures;
#define O(t, f) offsetof(t, f)
static const uint32_t c_layout[] = {
    sizeof(eng_desc), O(eng_desc, title), O(eng_desc, width), O(eng_desc, height), O(eng_desc, flags),
    O(eng_desc, max_frames), O(eng_desc, init), O(eng_desc, update), O(eng_desc, shutdown), O(eng_desc, user),
    sizeof(eng_frame), O(eng_frame, index), O(eng_frame, time), O(eng_frame, dt), O(eng_frame, width), O(eng_frame, height),
    sizeof(eng_input), O(eng_input, keys_down), O(eng_input, keys_pressed), O(eng_input, mouse_x), O(eng_input, mouse_y),
    O(eng_input, mouse_dx), O(eng_input, mouse_dy), O(eng_input, wheel), O(eng_input, buttons), O(eng_input, focused),
    O(eng_input, buttons_pressed), O(eng_input, keys_released), O(eng_input, keys_typed), O(eng_input, text),
    sizeof(eng_arena), O(eng_arena, base), O(eng_arena, cap), O(eng_arena, used),
    sizeof(eng_transforms), O(eng_transforms, px), O(eng_transforms, qx), O(eng_transforms, qw), O(eng_transforms, scale),
    sizeof(eng_spheres), O(eng_spheres, x), O(eng_spheres, r),
    sizeof(eng_camera), O(eng_camera, pos), O(eng_camera, yaw), O(eng_camera, pitch), O(eng_camera, fov_y), O(eng_camera, near),
    sizeof(eng_scene), O(eng_scene, mesh), O(eng_scene, count), O(eng_scene, capacity), O(eng_scene, mesh_count), O(eng_scene, bounds_min), O(eng_scene, bounds_max), O(eng_scene, tint),
    sizeof(eng_env), O(eng_env, fog_color), O(eng_env, wind), O(eng_env, water_level), O(eng_env, wave_height), O(eng_env, tint), O(eng_env, sky_sun),
    sizeof(eng_gfx), O(eng_gfx, shadow_size), O(eng_gfx, ao), O(eng_gfx, grass_density), O(eng_gfx, lod_scale), O(eng_gfx, vsync), O(eng_gfx, debug_view), O(eng_gfx, indoor),
    sizeof(eng_ground), sizeof(eng_sprite), sizeof(eng_line), sizeof(eng_quad), sizeof(eng_hollow),
    sizeof(eng_light), O(eng_light, pos), O(eng_light, radius), O(eng_light, color),
    sizeof(eng_gpu_memory), O(eng_gpu_memory, targets), O(eng_gpu_memory, buffers), O(eng_gpu_memory, budget), O(eng_gpu_memory, usage),
    sizeof(eng_skin_usage), O(eng_skin_usage, cutouts), O(eng_skin_usage, vertices), O(eng_skin_usage, largest_free), O(eng_skin_usage, resting), O(eng_skin_usage, waits), O(eng_skin_usage, unposed), O(eng_skin_usage, bones),
    ENG_VALIDATION, ENG_VSYNC, ENG_FULLSCREEN, ENG_HEADLESS, ENG_FX,
};

static void test_core(void) {
    CHECK(asm_layout_count == sizeof c_layout / sizeof *c_layout);
    for (uint32_t i = 0; i < sizeof c_layout / sizeof *c_layout; i++) {
        CHECK(asm_layout[i] == c_layout[i]);
    }

    CHECK(CALL(align_probe_0, 0, 0, 0) % 16 == 0);
    CHECK(CALL(align_probe_1, 0, 0, 0) % 16 == 0);
    CHECK(CALL(align_probe_2, 0, 0, 0) % 16 == 0);
    CHECK(CALL(align_probe_5, 0, 0, 0) % 16 == 0);

    CHECK((int)CALL(cpu_init, 0, 0, 0) == 1);

    CHECK(CALL(eng_streq, "abc", "abc", 0) == 1);
    CHECK(CALL(eng_streq, "abc", "abd", 0) == 0);
    CHECK(CALL(eng_streq, "abc", "ab", 0) == 0);
    CHECK(CALL(eng_streq, "", "", 0) == 1);
    CHECK(CALL(eng_parse_u64, "0", 0, 0) == 0);
    CHECK(CALL(eng_parse_u64, "1234567890123x", 0, 0) == 1234567890123u);
    CHECK(CALL(eng_parse_u64, "", 0, 0) == 0);

    eng_arena a;
    const uint64_t cap = 1ull << 30;
    CHECK((int)CALL(eng_arena_init, &a, cap, 0) == 0);
    uint8_t *p = (uint8_t *)CALL(eng_arena_alloc, &a, 3, 1);
    uint8_t *q = (uint8_t *)CALL(eng_arena_alloc, &a, 100, 64);
    CHECK(p == a.base && q == a.base + 64 && a.used == 164);
    memset(q, 0xab, 100);
    CHECK(CALL(eng_arena_alloc, &a, cap, 1) == 0);          /* too big */
    CHECK(CALL(eng_arena_alloc, &a, UINT64_MAX, 1) == 0);   /* overflow */
    CHECK(a.used == 164);
    CHECK(CALL(eng_arena_alloc, &a, cap - 164, 1) != 0);    /* exact fit */
    CHECK(CALL(eng_arena_alloc, &a, 1, 1) == 0);
    CALL(eng_arena_reset, &a, 0, 0);
    CHECK(a.used == 0);
    CALL(eng_arena_free, &a, 0, 0);
    CHECK(a.base == 0);
    CHECK((int)CALL(eng_arena_init, &a, 0, 0) == -22);

    const uint64_t t0 = CALL(eng_time_ns, 0, 0, 0), t1 = eng_time_ns();
    CHECK(t1 >= t0 && t1 - t0 < 1000000000u);
    CALL(eng_log, "engine: log smoke test", 0, 0);

}

/* Suites are independent, so make runs one process per suite in parallel */
int main(int argc, char **argv) {
    const struct { const char *name; void (*run)(void); } suites[] = {
        { "core", test_core }, { "math", test_math }, { "jobs", test_jobs },
    };
    for (int i = 0; i < 3; i++) {
        if (argc < 2 || strcmp(argv[1], suites[i].name) == 0) suites[i].run();
    }
    printf("%s: %d checks, %d failures\n", argc < 2 ? "all" : argv[1], checks, failures);
    return failures != 0 || checks == 0;
}
