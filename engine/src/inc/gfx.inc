; State shared between gfx modules.
%ifndef GFX_INC
%define GFX_INC
%include "vkutil.inc"

%define FRAMES_IN_FLIGHT 2
%define MAX_SC_IMAGES    8
%define MAX_TEXTURES     4096
%define PUSH_STAGES      (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT)
%define PUSH_SIZE        16               ; globals address, phase, param
%define MAX_LEVELS       14               ; depth pyramid mips, enough for 16k
%define LODS             4
%define FRAME_GLOBALS_SPACE 1024          ; transforms start here in the per-frame buffer
%define COMMAND_SIZE     VkDrawIndexedIndirectCommand_sizeof
%define STALE_MOVED      1                ; transforms
%define STALE_MESHES     2                ; mesh ids or count
%define STALE_COMMANDS 4               ; only some chunks have new meshes
%define SCENE_CHUNK      1024
%define MAX_CHUNKS       128
%define DYN_MESHES       4096             ; ENG_FX: skinned copies
%define DYN_MASKED       512              ; of those, with cut-out materials
%define DYN_IDS          (DYN_MESHES * 2) ; their ids. A destroyed copy's rests, see skin.asm: all can be replaced in one frame
%define DYN_VERTICES     (5 << 20)        ; their vertices, 160 MiB. Churn wants about a tenth of them free
%define COPY_FREE        0                ; g_dyn_state, a byte per skinned copy
%define COPY_NEW         1                ; not posed yet: draws nothing
%define COPY_POSED       2
%define COPY_RESTING     3                ; destroyed, frames in flight may still read its mesh entry
%define DEPTH_FORMAT     VK_FORMAT_D32_SFLOAT

struc gpu_buffer         ; device-local and persistently mapped
  .buffer   resq 1
  .memory   resq 1
  .mapped   resq 1
  .address  resq 1
  .size     resq 1
  .bytes    resq 1         ; of its memory, counted under .kind
  .kind     resq 1
endstruc

struc gpu_image
  .image    resq 1
  .view     resq 1
  .memory   resq 1
  .bytes    resq 1
  .kind     resq 1
endstruc

; What GPU memory is counted under, in the order of eng_gpu_memory
%define MEM_TEXTURES     0
%define MEM_MESHES       1
%define MEM_TARGETS      2
%define MEM_SHADOWS      3
%define MEM_BUFFERS      4
%define MEM_KINDS        5

%define CASCADES         3
%define PHASES           (3 + CASCADES)   ; early, late, one per cascade, the cells of the indoor light
%define CELL_PHASE       (2 + CASCADES)
%define SHADOW_SIZE      2048
%define HDR_FORMAT       VK_FORMAT_B10G11R11_UFLOAT_PACK32
%define MAX_LIGHTS       256
%define CLUSTER_COUNT    (16 * 9 * 24)
%define CLUSTER_STRIDE   64               ; u32 per cluster
%define TEXT_COLS        24
%define TEXT_ROWS        12

struc globals            ; matches Globals in shaders/common.glsl
  .matrices        resd 16 * (1 + CASCADES)
  .planes          resd 24 * (2 + CASCADES) ; the last six bound the indoor light's cells
  .cam_pos         resd 3
  .time            resd 1
  .sun_dir         resd 3
  .instance_count  resd 1
  .vertices        resq 1
  .meshes          resq 1
  .materials       resq 1
  .transforms      resq 1
  .mesh_ids        resq 1
  .visible         resq 1
  .commands        resq 1
  .remap           resq 1
  .lights          resq 1
  .clusters        resq 1
  .proj            resd 2
  .near            resd 1
  .lod_scale       resd 1
  .remap_stride    resd 1
  .bin_count       resd 1
  .debug           resd 1
  .light_count     resd 1
  .cascade_texel   resd 4
  .text            resq 1
  .overlay         resd 1
  .static_meshes   resd 1                  ; meshes from here on are skinned copies
  .bin_stride      resd 1
  .opaque_bins     resd 1
endstruc
%define FX_LINK 1016              ; fx_params address, behind the globals
%if globals_size > FX_LINK
  %error globals outgrew their space
%endif

; GPU timer marks. Interval n runs from mark n to mark n + 1.
%define MARK_START    0
%define MARK_EARLY    1
%define MARK_PYRAMID  2
%define MARK_LATE     3
%define MARK_SHADOW   4
%define MARK_LIGHTS   5
%define MARK_SHADE    6
%define MARK_POST     7
%define MARKS         8
%define MAX_MARKS     16

struc push                ; matches Push in shaders/common.glsl
  .globals         resq 1
  .phase           resd 1
  .param           resd 1
endstruc


struc sc_image
  .image    resq 1
  .view     resq 1
  .present  resq 1      ; semaphore, signalled when rendering is done
endstruc

struc frame_ctx
  .pool     resq 1
  .cmd      resq 1
  .acquire  resq 1      ; semaphore
  .data     resb gpu_buffer_size  ; globals, transforms, mesh ids, blank draw commands
  .stale    resq 1      ; STALE_* bits: what must be rewritten
  .moved    resq 2      ; the same for chunks of SCENE_CHUNK instances
  .remeshed resq 2
endstruc

extern g_instance, g_phys, g_dev, g_queue, g_queue_family, g_surface, g_flags, g_vk_errors
extern g_swapchain, g_sc_images, g_sc_w, g_sc_h, g_sc_format, g_sc_dirty
extern g_rw, g_rh, g_shadow_size, g_image_depth, g_marks
extern g_wl_display, g_wl_surface, g_x_conn, g_x_window, g_win_w, g_win_h, g_win_quit
extern g_frames, g_depth, g_globals, g_scene, g_scene_loaded, g_scene_buffer, g_index_offset
extern g_set, g_set_layout, g_target_set, g_target_layout, g_layout
extern g_pipe_depth, g_pipe_color, g_pipe_shadow, g_pipe_tonemap
extern g_pipe_cull, g_pipe_pack, g_pipe_pyramid, g_pipe_clusters
extern g_hdr, g_shadow, g_shadow_views, g_image_layers, g_props, g_mem_kind, g_has_budget, mem_budget
extern g_pyramid, g_pyramid_w, g_pyramid_h, g_pyramid_levels
extern g_cull_buffer, g_commands_offset, g_template_offset, g_bin_count, g_opaque_bins, g_dyn_bin, g_bin_stride
extern buffer_create, buffer_destroy, image_create, image_destroy
%endif
