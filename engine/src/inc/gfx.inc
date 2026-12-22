; State shared between gfx modules.
%ifndef GFX_INC
%define GFX_INC
%include "vkutil.inc"

%define FRAMES_IN_FLIGHT 2
%define MAX_SC_IMAGES    8
%define MAX_TEXTURES     1024
%define PUSH_STAGES      (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
%define PUSH_SIZE        8                ; address of this frame's globals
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
  .data     resb gpu_buffer_size  ; globals, transforms, mesh ids
  .stale    resq 1      ; instance data must be rewritten
endstruc

extern g_instance, g_phys, g_dev, g_queue, g_queue_family, g_surface, g_flags, g_vk_errors
extern g_swapchain, g_sc_images, g_sc_w, g_sc_h, g_sc_format, g_sc_dirty
extern g_wl_display, g_wl_surface, g_win_w, g_win_h, g_win_quit
extern g_frames, g_depth, g_globals, g_scene, g_scene_loaded, g_scene_buffer, g_index_offset
extern g_mesh_table, g_set, g_set_layout, g_layout, g_mesh_pipeline
extern buffer_create, buffer_destroy, image_create, image_destroy
%endif
