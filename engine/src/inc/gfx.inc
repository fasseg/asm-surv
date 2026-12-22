; State shared between gfx modules.
%ifndef GFX_INC
%define GFX_INC
%include "vkutil.inc"

%define FRAMES_IN_FLIGHT 2
%define MAX_SC_IMAGES    8
%define MAX_TEXTURES     1024
%define PUSH_STAGES      (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT)
%define PUSH_SIZE        16               ; globals address, phase, param
%define MAX_LEVELS       14               ; depth pyramid mips, enough for 16k
%define LODS             4
%define COMMAND_SIZE     VkDrawIndexedIndirectCommand_sizeof
%define STALE_MOVED      1                ; transforms
%define STALE_MESHES     2                ; mesh ids or count
%define DEPTH_FORMAT     VK_FORMAT_D32_SFLOAT

struc gpu_buffer         ; device-local and persistently mapped
  .buffer   resq 1
  .memory   resq 1
  .mapped   resq 1
  .address  resq 1
  .size     resq 1
endstruc

struc gpu_image
  .image    resq 1
  .view     resq 1
  .memory   resq 1
endstruc

struc globals            ; matches Globals in shaders/common.glsl
  .view_proj       resd 16
  .planes          resd 24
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
  .proj            resd 2
  .near            resd 1
  .lod_scale       resd 1
  .remap_stride    resd 1
  .bin_count       resd 1
  .debug           resd 1
  .pad             resd 1
endstruc

struc push                ; matches Push in shaders/common.glsl
  .globals         resq 1
  .phase           resd 1
  .param           resd 1
endstruc

%define FRAME_GLOBALS_SPACE 1024   ; transforms start here in the per-frame buffer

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
endstruc

extern g_instance, g_phys, g_dev, g_queue, g_queue_family, g_surface, g_flags, g_vk_errors
extern g_swapchain, g_sc_images, g_sc_w, g_sc_h, g_sc_format, g_sc_dirty
extern g_wl_display, g_wl_surface, g_win_w, g_win_h, g_win_quit
extern g_frames, g_depth, g_globals, g_scene, g_scene_loaded, g_scene_buffer, g_index_offset
extern g_set, g_set_layout, g_target_set, g_target_layout, g_layout
extern g_pipe_depth, g_pipe_color, g_pipe_cull, g_pipe_pyramid
extern g_pyramid, g_pyramid_w, g_pyramid_h, g_pyramid_levels
extern g_cull_buffer, g_commands_offset, g_template_offset, g_bin_count, g_opaque_bins
extern buffer_create, buffer_destroy, image_create, image_destroy
%endif
