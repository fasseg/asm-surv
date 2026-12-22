; State shared between gfx modules.
%ifndef GFX_INC
%define GFX_INC
%include "vkutil.inc"

%define FRAMES_IN_FLIGHT 2
%define MAX_SC_IMAGES    8

struc sc_image
  .image    resq 1
  .view     resq 1
  .present  resq 1      ; semaphore, signalled when rendering is done
endstruc

struc frame_ctx
  .pool     resq 1
  .cmd      resq 1
  .acquire  resq 1      ; semaphore
endstruc

extern g_instance, g_phys, g_dev, g_queue, g_queue_family, g_surface, g_flags, g_vk_errors
extern g_swapchain, g_sc_images, g_sc_w, g_sc_h, g_sc_format, g_sc_dirty
extern g_wl_display, g_wl_surface, g_win_w, g_win_h, g_win_quit
%endif
