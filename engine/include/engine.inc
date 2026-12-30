; Public API for assembly games. Keep in sync with engine.h (checked by make test).
%ifndef ENGINE_INC
%define ENGINE_INC

struc eng_desc
  .title       resq 1
  .width       resd 1
  .height      resd 1
  .flags       resd 1
  .reserved    resd 1
  .max_frames  resq 1      ; 0 = run until closed
  .init        resq 1      ; void (void *user), may be 0
  .update      resq 1      ; void (void *user, const eng_frame *), may be 0
  .shutdown    resq 1      ; void (void *user), may be 0
  .user        resq 1
endstruc

%define ENG_VALIDATION 1   ; Vulkan validation layer, eng_run returns 3 on any error
%define ENG_VSYNC      2
%define ENG_FULLSCREEN 4
%define ENG_HEADLESS   8         ; no window or input, renders at the requested size

%define ENG_FX         16        ; the full renderer

%define ENG_DEBUG_NO_OCCLUSION 1
%define ENG_DEBUG_NO_CULLING   2
%define ENG_DEBUG_NO_LOD       4
%define ENG_DEBUG_NO_SHADOWS   8

struc eng_frame
  .index       resq 1
  .time        resq 1      ; f64 seconds since start
  .dt          resd 1      ; f32 seconds
  .width       resd 1
  .height      resd 1
  .reserved    resd 1
endstruc

struc eng_input
  .keys_down     resq 4    ; bitset by evdev keycode
  .keys_pressed  resq 4    ; went down this frame
  .mouse_x       resd 1
  .mouse_y       resd 1
  .mouse_dx      resd 1    ; raw, unaccelerated
  .mouse_dy      resd 1
  .wheel         resd 1
  .buttons       resd 1    ; bit 0 left, 1 right, 2 middle
  .focused       resd 1
  .buttons_pressed resd 1
  .keys_released resq 4
  .keys_typed    resq 4    ; pressed or auto-repeated this frame
  .text          resb 32   ; typed this frame, UTF-8
endstruc

struc eng_arena
  .base   resq 1
  .cap    resq 1
  .used   resq 1
endstruc

struc eng_transforms        ; SoA, one float per object in each array
  .px      resq 1
  .py      resq 1
  .pz      resq 1
  .qx      resq 1
  .qy      resq 1
  .qz      resq 1
  .qw      resq 1
  .scale   resq 1
endstruc

struc eng_spheres           ; SoA
  .x       resq 1
  .y       resq 1
  .z       resq 1
  .r       resq 1
endstruc

struc eng_camera
  .pos     resd 3
  .yaw     resd 1           ; radians, 0 looks down -z
  .pitch   resd 1           ; positive looks up
  .fov_y   resd 1
  .near    resd 1
endstruc

struc eng_scene             ; starts like eng_transforms
  .transforms  resb eng_transforms_size
  .mesh        resq 1       ; u32 per instance
  .count       resq 1       ; may be changed, up to capacity
  .capacity    resq 1
  .mesh_count  resd 1
  .bounds_min  resd 3
  .bounds_max  resd 3
  .reserved    resd 1
  .tint        resq 1       ; ENG_FX only
endstruc

struc eng_light             ; point light
  .pos     resd 3
  .radius  resd 1           ; no effect beyond
  .color   resd 3           ; linear, intensity included
  .pad     resd 1
endstruc

; ENG_FX, see engine.h
%define ENG_NO_MESH 0xffffffff
struc eng_env
  .sun_color    resd 4
  .fog          resd 8
  .wind         resd 3
  .water_level  resd 1
  .rest         resd 12
  .tint         resd 4
  .sky_sun      resd 4
endstruc
struc eng_gfx
  .render_scale    resd 1
  .taa             resd 1
  .shadow_size     resd 1
  .shadow_distance resd 1
  .ao              resd 1
  .ssr             resd 1
  .fog             resd 1
  .bloom           resd 1
  .clouds          resd 1
  .water           resd 1
  .grass_density   resd 1
  .grass_distance  resd 1
  .lod_scale       resd 1
  .sharpen         resd 1
  .motion_blur     resd 1
  .vsync           resd 1
  .anisotropy      resd 1
  .mip_bias        resd 1
  .brightness      resd 1
  .debug_view      resd 1
  .indoor          resd 1
  .spare           resd 1
endstruc
struc eng_gpu_memory
  .textures  resq 1
  .meshes    resq 1
  .targets   resq 1
  .shadows   resq 1
  .buffers   resq 1
  .budget    resq 1
  .usage     resq 1
endstruc
struc eng_skin_usage
  .copies        resd 1
  .copy_limit    resd 1
  .cutouts       resd 1
  .cutout_limit  resd 1
  .vertices      resd 1
  .vertex_limit  resd 1
  .largest_free  resd 1
  .free_ranges   resd 1
  .resting       resd 1
  .waits         resd 1
  .unposed       resd 1
  .bones         resd 1
endstruc
%define eng_ground_size 16
%define eng_hollow_size 32
%define eng_sprite_size 48
%define eng_line_size   32
%define eng_quad_size   64

%define KEY_ESC 1
%define KEY_Q 16
%define KEY_W 17
%define KEY_E 18
%define KEY_SHIFT 42
%define KEY_A 30
%define KEY_S 31
%define KEY_D 32
%define KEY_F 33
%define KEY_M 50
%define KEY_O 24

%ifndef ENGINE_IMPL
extern eng_run, eng_quit, eng_input_get, eng_mouse_capture, eng_fullscreen
extern eng_time_ns, eng_log, eng_panic, eng_streq, eng_parse_u64
extern eng_scene_load, eng_scene_get, eng_scene_changed, eng_scene_moved, eng_camera_set, eng_sun_set
extern eng_screenshot, eng_debug_set, eng_lights_set, eng_overlay
extern eng_texture_detail, eng_gpu_memory_get, eng_gpu_memory_limit
extern eng_jobs_init, eng_jobs_shutdown, eng_parallel_for
extern eng_transforms_build, eng_transforms_stream, eng_cull_spheres, eng_sincos
extern eng_mat4_mul, eng_camera_matrix, eng_frustum_planes
extern eng_roof_get, eng_cover_get, eng_scene_touch, eng_pak_extra, eng_env_get, eng_gfx_set, eng_gfx_reset_history, eng_terrain_set, eng_grass_set, eng_noise_set, eng_hollows_set
extern eng_sprites_set, eng_lines_set, eng_quads_set, eng_seen, eng_pass_times
extern eng_skin_vertices_set, eng_skin_create, eng_skin_destroy, eng_skin_pose, eng_skin_posed, eng_skin_usage_get
extern eng_arena_init, eng_arena_alloc, eng_arena_reset, eng_arena_free
%endif
%endif
