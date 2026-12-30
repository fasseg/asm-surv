; The full renderer (ENG_FX). Layouts match shaders/fx.glsl.
%ifndef FX_INC
%define FX_INC

%define FX_HDR        0
%define FX_VELOCITY   1
%define FX_NORMAL     2
%define FX_AO_RAW     3
%define FX_AO         4
%define FX_SCENE      5
%define FX_HISTORY    6
%define FX_BLOOM      8
%define FX_SKY        14
%define FX_CLOUDS     15
%define FX_ENV        16               ; surroundings for reflections, ENV_LEVELS rows
%define FX_IMAGES     18
%define ENV_W         64
%define ENV_H         32
%define ENV_LEVELS    6
%define BLOOM_LEVELS  6
%define FX_SAMPLERS   5
%define FOG_W         128
%define FOG_H         72
%define FOG_D         64

%define TERRAIN_LEVELS  6
%define TERRAIN_BLOCKS  256
%define BLOCK_QUADS     32
%define MAX_BLADES      262144
%define MAX_SPRITES     8192
%define MAX_LINES       8192
%define MAX_QUADS       16384
%define MAX_BONES       16384
%define MAX_SKIN_JOBS   4096
%define MAX_HOLLOWS     128
%define GI_W            96               ; cells of the indoor light, GI_SIZE in shaders/fx.glsl
%define GI_H            32
%define GI_BURST        48               ; sweeps after a cut
%define GI_EVERY        16              ; frames between two looks at what stands in the cells
%define WEATHER_PARTICLES 12000

struc fx_params                        ; matches Fx in shaders/fx.glsl
  .view            resd 16
  .prev_view       resd 16
  .jitter          resd 2
  .prev_jitter     resd 2
  .render_size     resd 2
  .output_size     resd 2
  .prev_cam        resd 3
  .frame           resd 1
  .dt              resd 1
  .terrain_step    resd 1
  .terrain_n       resd 1
  .history         resd 1
  .env             resb eng_env_size
  .gfx             resb eng_gfx_size
  .ground          resb 10 * eng_ground_size
  .heights         resq 1
  .splat           resq 1
  .state           resq 1
  .prev_transforms resq 1
  .tints           resq 1
  .sprites         resq 1
  .lines           resq 1
  .quads           resq 1
  .blades          resq 1
  .blocks          resq 1
  .draws           resq 1
  .skin_vertices   resq 1
  .skin_jobs       resq 1
  .bones           resq 1
  .sprite_count    resd 1
  .line_count      resd 1
  .quad_count      resd 1
  .skin_count      resd 1
  .prev_time       resd 1
  .reset           resd 1
  .grass_tex       resd 1
  .grass_normal    resd 1
  .noise_tex       resd 1
  .hollow_count    resd 1                ; boxes of air under the ground, behind the roof's data
  .roof            resq 1
  .gi_spare        resd 2                ; keeps the vectors off the 16 byte marks
  .gi_origin       resd 3
  .gi_pad          resd 1
  .gi_before       resd 3
  .gi_flags        resd 1                ; 1 the cells are laid out again, 2 none holds light yet
endstruc
%if fx_params_size != 784
  %error fx_params does not match the shader
%endif

struc skin_job
  .src         resd 1
  .dst         resd 1
  .count       resd 1
  .skin_first  resd 1
  .first_bone  resd 1
  .pad         resd 3
endstruc

; Per-frame upload buffer
%define FXF_DRAWS     1024             ; blank indirect commands
%define FXF_SPRITES   2048
%define FXF_LINES     (FXF_SPRITES + MAX_SPRITES * eng_sprite_size)
%define FXF_QUADS     (FXF_LINES + MAX_LINES * eng_line_size)
%define FXF_JOBS      (FXF_QUADS + MAX_QUADS * eng_quad_size)
%define FXF_BONES     (FXF_JOBS + MAX_SKIN_JOBS * skin_job_size)
%define FXF_ROOF      (FXF_BONES + MAX_BONES * 48)
%define COVER_WORDS   2048             ; 256 x 256 bits behind the roof heights
%define HOLLOW_WORDS  ((MAX_HOLLOWS + 1) * 8)   ; behind the cover: the bounds of all of them, then the boxes
%define FXF_SIZE      (FXF_ROOF + 4096 + COVER_WORDS * 4 + HOLLOW_WORDS * 4)

; GPU-only buffer. The state goes on behind the draw commands, see ST_SKY_CUBE
%define FXG_STATE     0
%define FXG_DRAWS     256
%define FXG_BLOCKS    512
%define FXG_INDICES   (FXG_BLOCKS + 4 * TERRAIN_BLOCKS * 4)
%define FXG_BLADES    (FXG_INDICES + BLOCK_QUADS * BLOCK_QUADS * 6 * 4 + 64)
%define FXG_FLAT      (FXG_BLADES + MAX_BLADES * 16)   ; 2 x 2 zeros: heights and splat while there is no ground
%define FXG_SIZE      (FXG_FLAT + 16)
%define FX_DRAW_COUNT 6                ; terrain for camera and cascades, blades, tufts

extern g_gi_images, g_fxp_gi, g_fxp_cells
extern g_fx, g_fx_images, g_fog_images, g_fx_frame, g_fx_gpu, g_env, g_gfx, g_fx_fresh, g_fx_cut, g_terrain_n
extern g_skin_job_count, g_skin_jobs, g_skin_bones, g_skin_bone_count, g_skin_bones_before, g_grass_cells
extern g_fxp_depth, g_fxp_shadow, g_fxp_color
extern g_fxp_terrain_depth, g_fxp_terrain_shadow, g_fxp_terrain, g_fxp_grass_depth, g_fxp_grass
extern g_fxp_tuft_depth, g_fxp_tuft
extern g_fxp_sprite, g_fxp_final, g_fxp_ui
extern g_fxp_terrain_cull, g_fxp_grass_cull, g_fxp_skin, g_fxp_sky, g_fxp_clouds, g_fxp_ao, g_fxp_fog, g_fxp_compose, g_fxp_taa, g_fxp_bloom
%endif
